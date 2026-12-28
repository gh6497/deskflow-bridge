/* Native local sessions for the BlueZ GATT application. No root daemon, shell,
 * Python, network listener, bond edits or implicit background process.
 * SPDX-License-Identifier: Apache-2.0 */
#define _GNU_SOURCE
#include "ble_session.h"
#include "ble_hid.h"
#include "ble_reports.h"
#include <glib.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#define SESSION_MAGIC UINT32_C(0x44464253)
#define SESSION_VERSION 2
#define MAX_DESC 1024
#define MAX_REPORTS 64
#define STATUS_INTERVAL_US 5000
#define REQUEST_TIMEOUT_US 3000000
static const char *runtime_base="/run/user";
static const char *recovery_base="/run";
enum operation {
    ATTACH=1, REGISTER, REPORT, POLL_SESSION, DETACH, STATUS, REPLY, SELECT_PEER,
    STOP_SERVICE, ATTACH_LEGACY, STATUS_WITH_LAYOUT, ATTACH_DIRECTED, ATTACH_DIRECTED_BLE_ONLY,
    GET_IDENTITY, ATTACH_DIRECTED_DISCOVERY, POLL_DIRECTED_SESSION, GET_IDENTITY_WITH_NAME,
    ATTACH_TOUCH, ATTACH_TOUCH_DIRECTED, ATTACH_TOUCH_DISCOVERY, STATUS_TIMING
};
#define STATUS_READY 1u
#define STATUS_LEGACY_HANDLES 2u
#define STATUS_DIRECTED 4u
#define STATUS_BLE_ONLY 8u
#define STATUS_DISCOVERY 16u
#define STATUS_WAITING_FOR_SUBSCRIPTIONS 32u
#define STATUS_IDENTITY_WITH_NAME 64u
#define STATUS_TOUCH 128u
/* In POLL_DIRECTED_SESSION replies, bits 1..4 carry the four input channels
 * and bit 6 marks that progress is known (bit 5 is STATUS_WAITING_FOR_SUBSCRIPTIONS). */
#define STATUS_POLL_PROGRESS_KNOWN 64u
/* Attach bit 0 selects low handles. Bits 1, 3 and 4 require the Puck,
 * pen-hover and dedicated wheel layouts respectively. Older services reject unknown bits. */
#define TOUCH_HOVER_LAYOUT 2u
#define STATUS_READY_PEERS 4u /* STATUS_WITH_LAYOUT request ID extension. */
#define STYLUS_HOVER_LAYOUT 8u
#define WHEEL_MOUSE_LAYOUT 16u
#define STYLUS_LAYOUT_FLAGS (TOUCH_HOVER_LAYOUT | STYLUS_HOVER_LAYOUT)
#define POINTER_LAYOUT_FLAGS (STYLUS_LAYOUT_FLAGS | WHEEL_MOUSE_LAYOUT)
#define BLE_NAME_MAX_BYTES 248
/* Local native ABI only. Version and datagram length are always checked. */
struct message {
    uint32_t magic;
    uint16_t version, operation, id, size;
    uint8_t data[MAX_DESC];
};
#define HEADER_SIZE offsetof(struct message,data)
struct service {
    struct otg_ble_hid *hid;
    int client;
    unsigned registered;
    bool active, clean, shutdown, legacy_handles, client_tuning, ble_only, ever_attached;
    gint64 last_request;
    uint8_t descriptors[BLE_BRIDGE_INPUT_COUNT][MAX_DESC];
    uint16_t sizes[BLE_BRIDGE_INPUT_COUNT];
    const char *adapter;
    char peer[18];
    struct directed_service *directed;
};
struct otg_ble_session {
    int fd, latency_fd;
    bool ready, notified, alive;
    bool directed_status, waiting_for_subscriptions;
    unsigned progress;
    gint64 last_supervisor_note;
    bool in_flight, have_pointer_state;
    uint8_t pointer_state[2];
    uint8_t last_touch[OTG_REPORT_MAX_SIZE];
    gint64 request_deadline, last_request;
    uint64_t interval_us;
    char identity[18];
    char peer_name[BLE_NAME_MAX_BYTES + 1];
    bool identity_with_name;
    unsigned head, count;
    struct queued_report {
        uint16_t id;
        uint16_t size;
        uint8_t data[OTG_REPORT_MAX_SIZE];
        bool motion;
    } reports[MAX_REPORTS];
};

static bool valid_adapter(const char *name)
{
    if(strncmp(name,"hci",3) || !g_ascii_isdigit(name[3]))return false;
    char *end;unsigned long index=strtoul(name+3,&end,10);
    return !*end && index<UINT16_MAX;
}

static bool socket_path(uid_t uid,const char *adapter,char *dir,size_t dir_size,
                          struct sockaddr_un *address)
{
    if(!valid_adapter(adapter))return false;
    snprintf(dir,dir_size,"%s/%lu/deskflow-bridge",runtime_base,(unsigned long)uid);
    memset(address,0,sizeof(*address));address->sun_family=AF_UNIX;
    int n=snprintf(address->sun_path,sizeof(address->sun_path),"%s/ble-%s.sock",dir,adapter);
    return n>0 && (size_t)n<sizeof(address->sun_path);
}

static bool private_directory(const char *dir,uid_t uid,bool create)
{
    if(create && mkdir(dir,0700)<0 && errno!=EEXIST)return false;
    struct stat st;
    return !lstat(dir,&st) && S_ISDIR(st.st_mode) && st.st_uid==uid &&
           !(st.st_mode & 0077);
}

static bool peer_uid(int fd,uid_t uid)
{
    struct ucred cred;socklen_t size=sizeof(cred);
    return !getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&cred,&size) &&
           size==sizeof(cred) && cred.uid==uid;
}

static bool send_message(int fd,uint16_t operation,uint16_t id,
                           const void *data,uint16_t size)
{
    if(size>MAX_DESC)return false;
    struct message m={.magic=SESSION_MAGIC,.version=SESSION_VERSION,
        .operation=operation,.id=id,.size=size};
    if(size)memcpy(m.data,data,size);
    return send(fd,&m,HEADER_SIZE+size,MSG_NOSIGNAL|MSG_DONTWAIT)==(ssize_t)(HEADER_SIZE+size);
}

/* 1: valid packet, 0: retry, -1: EOF/malformed/fatal. MSG_TRUNC rejects an
 * oversized seqpacket instead of treating its truncated prefix as a report. */
static int receive_message(int fd,struct message *m)
{
    ssize_t n=recv(fd,m,sizeof(*m),MSG_DONTWAIT|MSG_TRUNC);
    if(n<0 && (errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR))return 0;
    if(n<(ssize_t)HEADER_SIZE || n>(ssize_t)sizeof(*m) ||
       m->magic!=SESSION_MAGIC || m->version!=SESSION_VERSION ||
       m->size>MAX_DESC || n!=(ssize_t)(HEADER_SIZE+m->size))return -1;
    return 1;
}

static bool idle_service(struct service *s)
{
    bool ok=!s->hid || otg_ble_hid_set_session(s->hid,false);
    s->active=false;s->registered=0;s->client_tuning=false;s->clean=ok;
    if (s->ble_only) s->shutdown=true;
    return ok;
}

static void drop_client(struct service *s)
{
    if(s->client>=0)close(s->client);
    s->client=-1;
    (void)idle_service(s);
}

static void expire_client(struct service *s,gint64 now)
{
    if(s->client>=0 && now-s->last_request>=5000000) {
        fprintf(stderr,"WARN: resident BLE session lease expired; releasing input\n");
        drop_client(s);
    }
}

static bool descriptor_matches(uint16_t id,const uint8_t *a,uint16_t a_size,
                               const uint8_t *b,uint16_t b_size)
{
    if(a_size==b_size && !memcmp(a,b,a_size))return true;
    uint8_t ha[BLE_REPORT_MAP_MAX],hb[BLE_REPORT_MAP_MAX];
    const size_t na=ble_hogp_descriptor(id,a,a_size,ha);
    const size_t nb=ble_hogp_descriptor(id,b,b_size,hb);
    return na && na==nb && !memcmp(ha,hb,na);
}

static bool register_descriptor(struct service *s,const struct message *m)
{
    int index=ble_input_index(m->id);
    if(index<0 || index>=BLE_BRIDGE_INPUT_COUNT || m->size<6 || s->active)return false;
    if(s->hid) {
        if(!descriptor_matches(m->id,s->descriptors[index],s->sizes[index],m->data,m->size)) {
            fprintf(stderr,"ERROR: resident BLE report schema differs; stop the service explicitly to change it (CCC continuity will be lost)\n");
            return false;
        }
    } else {
        memcpy(s->descriptors[index],m->data,m->size);s->sizes[index]=m->size;
    }
    s->registered|=1u<<index;
    if(s->registered!=(1u<<BLE_BRIDGE_INPUT_COUNT)-1)return true;
    if(!s->hid) {
        s->hid=otg_ble_hid_create_resident(s->adapter,s->legacy_handles);
        if(!s->hid)return false;
        if(s->peer[0] && !otg_ble_hid_set_peer(s->hid,s->peer)) {
            otg_ble_hid_destroy(s->hid);s->hid=NULL;return false;
        }
        const struct otg_hid_transport_ops *ops=otg_ble_hid_ops();
        for (unsigned i=0;i<BLE_BRIDGE_INPUT_COUNT;i++) {
            if (!ops->register_report(s->hid,ble_report_id(i),s->descriptors[i],s->sizes[i])) {
                otg_ble_hid_destroy(s->hid);s->hid=NULL;return false;
            }
        }
    }
    s->active=otg_ble_hid_set_session(s->hid,true);
    return s->active;
}

static bool reply_status_with_flags(struct service *s,int fd,bool ok,uint8_t flags)
{
    if(s->active && s->hid && otg_ble_hid_ops()->ready(s->hid))flags|=STATUS_READY;
    uint8_t status[2]={flags,
                       s->client<0 && !s->active && s->clean};
    return send_message(fd,REPLY,ok?0:1,status,sizeof(status));
}

static bool reply_status(struct service *s,int fd,bool ok)
{
    return reply_status_with_flags(s,fd,ok,0);
}

static bool reply_timing(struct service *s,int fd)
{
    uint8_t payload[8]={0};
    bool tuning=(s->hid ? otg_ble_hid_tuning_active(s->hid) : otg_ble_hid_env_has_latency_fd()) ||
                s->client_tuning;
    uint32_t interval_us=s->hid ? otg_ble_hid_observed_interval_us(s->hid) : 0;
    payload[0]=tuning ? 1 : 0;
    memcpy(payload+4,&interval_us,sizeof(interval_us));
    return send_message(fd,REPLY,0,payload,sizeof(payload));
}

static bool reply_identity(int fd, const char *identity, const char *name)
{
    if (!identity) return false;
    uint8_t data[17 + BLE_NAME_MAX_BYTES];
    memcpy(data, identity, 17);
    size_t length = name ? strlen(name) : 0;
    if (length > BLE_NAME_MAX_BYTES) {
        const char *end;
        g_utf8_validate(name, BLE_NAME_MAX_BYTES, &end);
        length = (size_t)(end - name);
    }
    if (length) memcpy(data + 17, name, length);
    return send_message(fd, REPLY, 0, data, (uint16_t)(17 + length));
}

static bool handle_session(struct service *s,const struct message *m)
{
    switch(m->operation) {
    case SELECT_PEER:
        if(s->active || s->registered || m->id)return false;
        /* Empty selection explicitly opts in to automatic binding. Older v2
         * services reject it, preventing use of their legacy peer selection. */
        if(!m->size)return !s->peer[0];
        if(m->size!=17)return false;
        for(unsigned i=0;i<17;i++) {
            if(i%3==2 ? m->data[i]!=':' : !g_ascii_isxdigit(m->data[i]))return false;
        }
        char peer[18];memcpy(peer,m->data,17);peer[17]=0;
        for(unsigned i=0;i<17;i++)peer[i]=g_ascii_toupper(peer[i]);
        if (s->hid && !s->peer[0]) {
            /* Automatic selection pinned the identity in the GATT backend. A
             * saved profile can reuse that exact binding, even while offline. */
            const char *identity = otg_ble_hid_identity(s->hid);
            return identity && !strcmp(identity, peer);
        }
        if((s->peer[0] && strcmp(s->peer,peer)) ||
           (s->hid && !otg_ble_hid_set_peer(s->hid,peer)))return false;
        memcpy(s->peer,peer,sizeof(peer));
        return true;
    case REGISTER:return register_descriptor(s,m);
    case REPORT:
        if(!s->active || !ble_valid_report(m->id,m->data,m->size))return false;
        /* The client can have observed readiness just before a disconnect.
         * Drop this stale report without caching it or killing the session;
         * the reply carries ready=false and Deskflow will release its screen. */
        if(!otg_ble_hid_ops()->ready(s->hid))return true;
        return otg_ble_hid_ops()->send(s->hid,m->id,m->data,m->size);
    case POLL_SESSION:
        if(m->size && m->size!=sizeof(uint64_t))return false;
        if(m->size && s->active && otg_ble_hid_ops()->ready(s->hid)) {
            uint64_t us;memcpy(&us,m->data,sizeof(us));
            if(us<7500 || us>4000000)return false;
            s->client_tuning=true;
            otg_ble_hid_set_interval(s->hid,us);
        }
        return true;
    default:return false;
    }
}

#include "ble_multi_session.inc"

struct pending_peer {int fd;gint64 deadline;bool owner;};
static void handle_pending(struct service *s,struct pending_peer *p)
{
    struct message m;int result=receive_message(p->fd,&m);
    if(!result && g_get_monotonic_time()<p->deadline)return;
    if (result==1 && s->directed) {
        if (multi_request(s,p->fd,p->owner,&m)) p->fd=-1;
        if (p->fd>=0) close(p->fd);
        p->fd=-1;
        return;
    }
    if(result==1 && !m.size) {
        if(m.operation==STATUS && !m.id)(void)reply_status(s,p->fd,true);
        else if(m.operation==STATUS_WITH_LAYOUT && (m.id==0 || m.id==TOUCH_HOVER_LAYOUT || m.id==STYLUS_LAYOUT_FLAGS || m.id==POINTER_LAYOUT_FLAGS))
            (void)reply_status_with_flags(s,p->fd,true,STATUS_TOUCH |
                (s->legacy_handles?STATUS_LEGACY_HANDLES:0) | (s->ble_only?STATUS_BLE_ONLY:0));
        else if(m.operation==STATUS_TIMING && !m.id)(void)reply_timing(s,p->fd);
        else if(m.operation==STOP_SERVICE && !m.id && p->owner) {
            bool ok=s->client<0 && !s->active && s->clean;
            if(reply_status(s,p->fd,ok) && ok)s->shutdown=true;
        }
        else if(m.operation==ATTACH_TOUCH && p->owner) {
            bool ok=s->client<0 && s->clean && !s->shutdown &&
                     (m.id & ~POINTER_LAYOUT_FLAGS)==(unsigned)s->legacy_handles;
            if(ok){s->client=p->fd;s->registered=0;s->last_request=g_get_monotonic_time();}
            bool sent=reply_status_with_flags(s,p->fd,ok,STATUS_IDENTITY_WITH_NAME);
            if(ok && sent){s->ever_attached=true;p->fd=-1;return;}
            if(ok)s->client=-1;
        }
    }
    close(p->fd);p->fd=-1;
}

int otg_ble_supervisor_fd(void)
{
    const char *value = getenv("OTG_BLE_SUPERVISOR_FD");
    if (!value || !g_ascii_isdigit(*value)) return -1;
    char *end;
    long fd = strtol(value,&end,10);
    if (*end || fd < 3 || fd > INT32_MAX) return -1;
    int type;
    socklen_t length = sizeof(type);
    struct pollfd supervisor = {.fd=(int)fd};
    if (getsockopt((int)fd,SOL_SOCKET,SO_TYPE,&type,&length) || type!=SOCK_SEQPACKET ||
        !peer_uid((int)fd,0) || poll(&supervisor,1,0)!=0 ||
        fcntl((int)fd,F_SETFD,FD_CLOEXEC)<0) return -1;
    /* The privileged endpoint sends this only after verifying the adapter mode. */
    char proof;
    if (recv((int)fd,&proof,1,MSG_DONTWAIT | MSG_TRUNC)!=1 || proof!='L') return -1;
    return (int)fd;
}

static int service_run(const char *adapter,bool legacy_handles,const char *instance,
                       int supervisor_fd,bool watch_startup,volatile sig_atomic_t *stop)
{
    if(geteuid()==0){fprintf(stderr,"ERROR: run --ble-service as an ordinary user, without sudo\n");return 2;}
    char dir[128],lock_name[160];struct sockaddr_un address;
    if(!socket_path(getuid(),adapter,dir,sizeof(dir),&address) ||
       !private_directory(dir,getuid(),true)) {
        fprintf(stderr,"ERROR: resident BLE requires a private /run/user/UID/deskflow-bridge directory\n");return 1;
    }
    snprintf(lock_name,sizeof(lock_name),"%s/ble-%s.lock",dir,adapter);
    int lock=open(lock_name,O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    struct stat st;
    if(lock<0 || fstat(lock,&st) || st.st_uid!=getuid() || !S_ISREG(st.st_mode) ||
       (st.st_mode & 0077) || flock(lock,LOCK_EX|LOCK_NB)) {
        if(lock>=0)close(lock);
        fprintf(stderr,"ERROR: another resident BLE service owns this adapter or lock is unsafe\n");return 1;
    }
    int listener=-1,result=1;bool bound=false;
    if(lstat(address.sun_path,&st)==0) {
        if(!S_ISSOCK(st.st_mode) || st.st_uid!=getuid())goto out;
        if(unlink(address.sun_path))goto out;
    } else if(errno!=ENOENT)goto out;
    listener=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
    if(listener<0 || bind(listener,(struct sockaddr *)&address,sizeof(address)))goto out;
    bound=true;
    if(chmod(address.sun_path,0600) || listen(listener,OTG_BLE_MAX_PHONES + 4))goto out;
    struct service s={.client=-1,.clean=true,.adapter=adapter,.legacy_handles=legacy_handles,.ble_only=supervisor_fd>=0};
    struct directed_service multi={0};
    for (size_t i=0;i<G_N_ELEMENTS(multi.client);i++) multi.client[i].fd=-1;
    if (instance) {
        s.directed=&multi;
        s.hid=otg_ble_hid_create_directed(adapter,legacy_handles,instance);
        if (!s.hid) {fprintf(stderr,"ERROR: verified bluetoothd instance unavailable\n");goto out;}
    }
    struct pending_peer pending[OTG_BLE_MAX_PHONES + 4];
    for(size_t i=0;i<G_N_ELEMENTS(pending);i++)pending[i].fd=-1;
    fprintf(stderr,"INFO: resident BLE service listening on %s (%s mode, %s handles); idle, no advertisement; keep this process running between bridge sessions\n",
            address.sun_path,s.directed?"multi-device directed BLE-only":(s.ble_only?"single-device BLE-only":"single-device"),legacy_handles?"legacy":"standard");
    result=0;
    while(!*stop && !s.shutdown) {
        struct pollfd supervisor={.fd=supervisor_fd};
        if (supervisor_fd>=0 && poll(&supervisor,1,0)>0) {result=1;break;}
        struct pollfd startup={.fd=STDIN_FILENO,.events=POLLIN};
        if (watch_startup && !(s.directed ? multi.ever_attached : s.ever_attached) && poll(&startup,1,0)>0) break;
        if(s.hid && !otg_ble_hid_ops()->poll(s.hid)){result=1;break;}
        if (s.directed) multi_tick(&s);
        if(s.client>=0) {
            struct message m;int n=receive_message(s.client,&m);
            if(n<0)drop_client(&s);
            else if(n>0) {
                s.last_request=g_get_monotonic_time();
                if(m.operation==DETACH && !m.size && !m.id) {
                    bool ok=idle_service(&s);
                    (void)reply_status(&s,s.client,ok);
                    close(s.client);s.client=-1;
                } else if (m.operation == GET_IDENTITY || m.operation == GET_IDENTITY_WITH_NAME) {
                    const char *identity = !m.size && !m.id && s.active ? otg_ble_hid_identity(s.hid) : NULL;
                    char *name = identity && m.operation == GET_IDENTITY_WITH_NAME ?
                        otg_ble_hid_dup_peer_name(s.hid) : NULL;
                    if (!reply_identity(s.client, identity, name)) drop_client(&s);
                    g_free(name);
                } else if(!reply_status(&s,s.client,handle_session(&s,&m)))drop_client(&s);
            }
            else expire_client(&s,g_get_monotonic_time());
        }
        for(size_t i=0;i<G_N_ELEMENTS(pending);i++) {
            if(pending[i].fd<0) {
                int fd=accept4(listener,NULL,NULL,SOCK_CLOEXEC|SOCK_NONBLOCK);
                if(fd<0)continue;
                bool owner=peer_uid(fd,getuid());
                if(!owner && !peer_uid(fd,0)){close(fd);continue;}
                pending[i]=(struct pending_peer){fd,g_get_monotonic_time()+1000000,owner};
            }
            handle_pending(&s,&pending[i]);
        }
        /* IPC wakes us immediately, including the next request from a client
         * that just received a reply. A sleep here caps throughput at 1k RPC/s.
         * The bounded timeout also pumps BlueZ and the last coalesced pointer
         * report when no socket input arrives. Never busy-spin while idle. */
        struct pollfd fds[2 + G_N_ELEMENTS(pending) + G_N_ELEMENTS(multi.client)]={
            {listener,POLLIN,0},{s.client,POLLIN,0}};
        for(size_t i=0;i<G_N_ELEMENTS(pending);i++)
            fds[i+2]=(struct pollfd){pending[i].fd,POLLIN,0};
        for (size_t i=0;i<G_N_ELEMENTS(multi.client);i++)
            fds[2+G_N_ELEMENTS(pending)+i]=(struct pollfd){multi.client[i].fd,POLLIN,0};
        if(!*stop && !s.shutdown && poll(fds,G_N_ELEMENTS(fds),(s.active || multi_count(&multi))?1:50)<0 && errno!=EINTR) {
            result=1;break;
        }
    }
    if (s.directed) {
        for (size_t i=0;i<G_N_ELEMENTS(multi.client);i++)
            if (multi.client[i].fd>=0) multi_drop(&s,&multi.client[i],false);
        if (!s.clean) result=1;
    } else {
        drop_client(&s);
        if (s.ble_only && !s.clean) result=1;
    }
    for(size_t i=0;i<G_N_ELEMENTS(pending);i++)if(pending[i].fd>=0)close(pending[i].fd);
    if(s.hid) {
        fprintf(stderr,"WARN: resident BLE service stopping; unregistering GATT loses CCC continuity\n");
        otg_ble_hid_destroy(s.hid);
    }
out:
    if(listener>=0)close(listener);
    if(bound)unlink(address.sun_path);
    close(lock);
    return result;
}

int otg_ble_service_run(const char *adapter,bool legacy_handles,volatile sig_atomic_t *stop)
{
    int supervisor_fd = otg_ble_supervisor_fd();
    bool watch_startup = supervisor_fd >= 0 && getenv("OTG_BLE_GUI_STARTUP") != NULL;
    int result = service_run(adapter,legacy_handles,NULL,supervisor_fd,watch_startup,stop);
    if (supervisor_fd >= 0) close(supervisor_fd);
    return result;
}

int otg_ble_multi_service_run(const char *adapter,bool legacy_handles,const char *instance,
                              int supervisor_fd,bool watch_startup,volatile sig_atomic_t *stop)
{ return service_run(adapter,legacy_handles,instance,supervisor_fd,watch_startup,stop); }

static int connect_service(uid_t uid,const char *adapter)
{
    char dir[128];struct sockaddr_un address;
    if(!socket_path(uid,adapter,dir,sizeof(dir),&address) ||
       !private_directory(dir,uid,false))return -1;
    int fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
    if(fd<0)return -1;
    if(connect(fd,(struct sockaddr *)&address,sizeof(address)) || !peer_uid(fd,uid)) {
        close(fd);return -1;
    }
    return fd;
}

static bool valid_reply(const struct message *reply)
{return reply->operation==REPLY && reply->size==2 && reply->id==0;}

static bool wait_reply(int fd,struct message *reply,gint64 deadline)
{
    struct pollfd pfd={fd,POLLIN,0};
    while(g_get_monotonic_time()<deadline) {
        int n=poll(&pfd,1,50);
        if(n<0 && errno==EINTR)continue;
        if(n<0 || (pfd.revents & (POLLERR|POLLNVAL)))return false;
        if(!n)continue;
        return receive_message(fd,reply)==1;
    }
    return false;
}

static bool request(int fd,uint16_t operation,uint16_t id,const void *data,
                       uint16_t size,struct message *reply)
{
    if (!send_message(fd,operation,id,data,size) ||
        !wait_reply(fd,reply,g_get_monotonic_time()+REQUEST_TIMEOUT_US)) return false;
    if (operation == STATUS_WITH_LAYOUT && (id & STATUS_READY_PEERS)) {
        if (reply->operation != REPLY || reply->id || reply->size < 2 ||
            reply->size > 2 + OTG_BLE_MAX_PHONES * 17 || (reply->size - 2) % 17) return false;
        for (unsigned offset = 2; offset < reply->size; offset += 17) {
            for (unsigned i = 0; i < 17; ++i) {
                const uint8_t ch = reply->data[offset + i];
                if (i % 3 == 2 ? ch != ':' : !g_ascii_isxdigit(ch)) return false;
            }
        }
        return true;
    }
    if (operation == GET_IDENTITY || operation == GET_IDENTITY_WITH_NAME) {
        const uint16_t max_size = operation == GET_IDENTITY ? 17 : 17 + BLE_NAME_MAX_BYTES;
        return reply->operation == REPLY && !reply->id && reply->size >= 17 && reply->size <= max_size;
    }
    if (operation == STATUS_TIMING) {
        return reply->operation == REPLY && !reply->id && reply->size == 8;
    }
    return valid_reply(reply);
}

static void notify_supervisor(struct otg_ble_session *s,const char *adapter,bool ready)
{
    if(s->latency_fd>=0) {
        char message[64];int n=snprintf(message,sizeof(message),"%s:%s\n",ready?"ready":"not-ready",adapter);
        (void)send(s->latency_fd,message,(size_t)n,MSG_DONTWAIT|MSG_NOSIGNAL);
    }
}

/* Adapter is needed for the supervisor notification but never comes from IPC. */
struct session_owner {struct otg_ble_session session;char adapter[16];};
static struct otg_ble_session *session_open(const char *adapter,bool legacy_handles,
                                            const char *peer,const char *screen)
{
    if(!valid_adapter(adapter))return NULL;
    int fd=connect_service(getuid(),adapter);
    if(fd<0){fprintf(stderr,"ERROR: start deskflow-bridge --ble-service --adapter %s as this ordinary user first\n",adapter);return NULL;}
    struct message reply;
    uint8_t identity[17+255];
    size_t length=0;
    uint16_t operation=ATTACH_TOUCH;
    if (screen) {
        if ((peer && strlen(peer)!=17) || !*screen || strlen(screen)>255) {close(fd);return NULL;}
        operation=peer?ATTACH_TOUCH_DIRECTED:ATTACH_TOUCH_DISCOVERY;
        if (peer) {memcpy(identity,peer,17);length=17;}
        memcpy(identity+length,screen,strlen(screen));
        length+=strlen(screen);
    }
    if(!request(fd,operation,
                POINTER_LAYOUT_FLAGS | (unsigned)legacy_handles,identity,(uint16_t)length,&reply)) {
        fprintf(stderr,"ERROR: resident BLE service busy, unavailable, or incompatible with the touchscreen or handle layout. Stop the old service when idle and start the updated version.\n");
        close(fd);return NULL;
    }
    struct session_owner *owner=g_new0(struct session_owner,1);
    struct otg_ble_session *s=&owner->session;
    s->fd=fd;s->alive=true;s->latency_fd=-1;
    s->directed_status=screen && (reply.data[0]&STATUS_DISCOVERY);
    s->identity_with_name = (reply.data[0] & STATUS_IDENTITY_WITH_NAME) != 0;
    g_strlcpy(owner->adapter,adapter,sizeof(owner->adapter));
    const char *value=getenv("OTG_BLE_LATENCY_FD");
    if(value && *value) {
        char *end;long latency=strtol(value,&end,10);
        int type;socklen_t length=sizeof(type);
        if(!*end && latency>=3 && latency<=INT32_MAX &&
           !getsockopt((int)latency,SOL_SOCKET,SO_TYPE,&type,&length) && type==SOCK_DGRAM)
            s->latency_fd=(int)latency;
    }
    fprintf(stderr,"INFO: attached to resident BLE service (%s mode); waiting for genuine phone subscriptions\n",
            screen?"multi-device directed":"single-device");
    return s;
}

struct otg_ble_session *otg_ble_session_open(const char *adapter,bool legacy_handles)
{ return session_open(adapter,legacy_handles,NULL,NULL); }

struct otg_ble_session *otg_ble_directed_session_open(const char *adapter,bool legacy_handles,
                                                      const char *peer,const char *screen)
{ return session_open(adapter,legacy_handles,peer,screen); }

static bool session_rpc(struct otg_ble_session *s,uint16_t op,uint16_t id,
                          const void *data,uint16_t size)
{
    struct message reply;
    if(!s->alive)return false;
    if(!request(s->fd,op,id,data,size,&reply)) {
        s->alive=false;s->ready=false;return false;
    }
    s->ready=(reply.data[0]&STATUS_READY)!=0;
    s->waiting_for_subscriptions=(reply.data[0]&STATUS_WAITING_FOR_SUBSCRIPTIONS)!=0;
    return true;
}

bool otg_ble_session_waiting_for_subscriptions(const struct otg_ble_session *s)
{
    return s->alive && s->waiting_for_subscriptions;
}
unsigned otg_ble_session_progress(const struct otg_ble_session *s)
{
    return s->alive ? s->progress : 0;
}
bool otg_ble_session_set_peer(struct otg_ble_session *s,const char *address)
{
    if(!address)return session_rpc(s,SELECT_PEER,0,NULL,0);
    return strlen(address)==17 && session_rpc(s,SELECT_PEER,0,address,17);
}
static bool session_register(void *ctx,uint16_t id,const uint8_t *data,uint16_t size)
{return session_rpc(ctx,REGISTER,id,data,size);}

const char *otg_ble_session_peer_name(const struct otg_ble_session *s)
{
    return s->ready && s->alive && s->peer_name[0] ? s->peer_name : NULL;
}

static const char *session_identity(void *ctx)
{
    struct otg_ble_session *s=ctx;
    if (!s->ready || !s->alive) return NULL;
    if (!s->identity[0]) {
        struct message reply;
        // POLL may already be in flight when the GUI first observes readiness.
        if (s->in_flight) {
            if (!wait_reply(s->fd, &reply, s->request_deadline) || !valid_reply(&reply)) return NULL;
            s->in_flight = false;
            s->ready = (reply.data[0] & STATUS_READY) != 0;
            if (!s->ready) return NULL;
        }
        const uint16_t op = s->identity_with_name ? GET_IDENTITY_WITH_NAME : GET_IDENTITY;
        if (!request(s->fd, op, 0, NULL, 0, &reply)) return NULL;
        memcpy(s->identity,reply.data,17);s->identity[17]=0;
        const size_t length = reply.size - 17;
        s->peer_name[0] = 0;
        if (length && g_utf8_validate((const char *)reply.data + 17, (gssize)length, NULL)) {
            memcpy(s->peer_name, reply.data + 17, length);
            s->peer_name[length] = 0;
        }
    }
    return s->identity;
}

static bool session_fail(struct otg_ble_session *s,const char *reason)
{
    fprintf(stderr,"ERROR: resident BLE %s; releasing session input\n",reason);
    s->alive=s->ready=s->in_flight=false;s->count=0;
    /* The service sees EOF and releases keys even if the caller has not yet
     * reached its normal close path. Never silently lose a state barrier. */
    if(s->fd>=0)(void)shutdown(s->fd,SHUT_RDWR);
    return false;
}

/* One outstanding request keeps IPC v2 reply ordering unambiguous and bounds
 * the kernel queue. Everything behind it stays here, where motion can still
 * be replaced. Frequent stop checks/ticks only drain a nonblocking reply;
 * they do not each initiate a synchronous status round trip. */
static bool session_pump(struct otg_ble_session *s,bool poll_status)
{
    if(!s->alive)return false;
    gint64 now=g_get_monotonic_time();
    if(s->in_flight) {
        struct message reply;int n=receive_message(s->fd,&reply);
        if(n<0 || (n>0 && (!valid_reply(&reply) || reply.size!=2)))return session_fail(s,"reply failed");
        if(!n) {
            if(now>=s->request_deadline)return session_fail(s,"reply timed out");
            return true;
        }
        s->in_flight=false;s->ready=(reply.data[0]&STATUS_READY)!=0;
        s->waiting_for_subscriptions=(reply.data[0]&STATUS_WAITING_FOR_SUBSCRIPTIONS)!=0;
        s->progress = (reply.data[0] & STATUS_POLL_PROGRESS_KNOWN) ?
            (OTG_BLE_SUBSCRIPTIONS_KNOWN | ((reply.data[0] >> 1) & OTG_BLE_ALL_SUBSCRIPTIONS)) : 0;
        if(!s->ready) {
            s->count=0;s->have_pointer_state=false;s->interval_us=0;s->identity[0]=0;s->peer_name[0]=0;
            memset(s->last_touch,0,sizeof(s->last_touch));
        }
    }
    uint16_t op=s->directed_status?POLL_DIRECTED_SESSION:POLL_SESSION,id=0,size=0;
    const void *data=NULL;
    bool report=s->ready && s->count && !s->interval_us;
    if(report) {
        struct queued_report *r=&s->reports[s->head];
        op=REPORT;id=r->id;size=r->size;data=r->data;
    } else if(s->interval_us || (poll_status && now-s->last_request>=STATUS_INTERVAL_US)) {
        if(s->interval_us){data=&s->interval_us;size=sizeof(s->interval_us);}
    } else return true;
    if(!send_message(s->fd,op,id,data,size))return session_fail(s,"request failed");
    if(report){s->head=(s->head+1)%MAX_REPORTS;s->count--;}
    else s->interval_us=0;
    s->in_flight=true;s->last_request=now;s->request_deadline=now+REQUEST_TIMEOUT_US;
    return true;
}

static bool session_send(void *ctx,uint16_t id,const uint8_t *data,uint16_t size)
{
    struct otg_ble_session *s=ctx;
    if(!ble_valid_report(id,data,size))return false;
    if(!session_pump(s,false))return false;
    if(!s->ready)return true; /* A reply just reported a phone disconnect. */
    bool pointer=id==AOA_HID_ID_MOUSE;
    bool motion=pointer && s->have_pointer_state &&
        !memcmp(s->pointer_state,data,2) &&
        !data[OTG_POINTER_WHEEL_OFFSET] && !data[OTG_POINTER_PAN_OFFSET];
    if (id==OTG_HID_ID_TOUCH) motion=ble_drag_motion(s->last_touch,data);
    struct queued_report *last=s->count ? &s->reports[(s->head+s->count-1)%MAX_REPORTS] : NULL;
    if(motion && last && last->motion && last->id==id && !memcmp(last->data,data,2)) {
        memcpy(last->data,data,size);
    } else {
        if(s->count==MAX_REPORTS)return session_fail(s,"input queue full");
        struct queued_report *r=&s->reports[(s->head+s->count++)%MAX_REPORTS];
        r->id=id;r->size=size;r->motion=motion;memcpy(r->data,data,size);
    }
    if(pointer){memcpy(s->pointer_state,data,2);s->have_pointer_state=true;}
    if(id==OTG_HID_ID_TOUCH)memcpy(s->last_touch,data,size);
    return session_pump(s,false);
}
static bool session_ready(void *ctx){return ((struct otg_ble_session *)ctx)->ready;}
static bool session_poll(void *ctx)
{
    struct otg_ble_session *s=ctx;
    if(s->latency_fd>=0) {
        char text[96];ssize_t size;
        while((size=recv(s->latency_fd,text,sizeof(text)-1,MSG_DONTWAIT))>0) {
            text[size]=0;
            if(!g_str_has_prefix(text,"interval_us="))continue;
            char *end;uint64_t candidate=g_ascii_strtoull(text+12,&end,10);
            if((*end=='\n' || !*end) && candidate>=7500 && candidate<=4000000)s->interval_us=candidate;
        }
    }
    bool ok=session_pump(s,true);
    gint64 now=g_get_monotonic_time();
    if(s->ready!=s->notified || now-s->last_supervisor_note>=100000) {
        struct session_owner *owner=(struct session_owner *)s;
        /* A rapid HCI reconnect may occur between two local IPC polls. Repeat
         * the current readiness periodically so the supervisor cannot remain
         * stuck at not-ready after observing that disconnect itself. */
        notify_supervisor(s,owner->adapter,s->ready);s->last_supervisor_note=now;
    }
    if(s->ready!=s->notified) {
        s->notified=s->ready;
        fprintf(stderr,"INFO: BLE resident input channel %s\n",s->ready?"ready":"disconnected");
    }
    return ok;
}
static void session_close(void *ctx)
{
    struct otg_ble_session *s=ctx;
    if(s->fd<0)return;
    struct session_owner *owner=(struct session_owner *)s;
    notify_supervisor(s,owner->adapter,false);
    struct message reply;
    /* Discard unsent input on exit; DETACH itself releases keys/range. Consume
     * the outstanding reply first so it cannot be mistaken for DETACH's ACK. */
    s->count=0;
    bool drained=!s->in_flight || (wait_reply(s->fd,&reply,s->request_deadline) && valid_reply(&reply));
    if(!s->alive || !drained || !request(s->fd,DETACH,0,NULL,0,&reply))
        fprintf(stderr,"WARN: resident BLE detach was not acknowledged\n");
    close(s->fd);s->fd=-1;s->alive=s->ready=false;
}
static const struct otg_hid_transport_ops SESSION_OPS={session_register,session_send,session_poll,session_ready,session_close,session_identity,NULL,false};
const struct otg_hid_transport_ops *otg_ble_session_ops(void){return &SESSION_OPS;}
void otg_ble_session_destroy(struct otg_ble_session *s)
{if(s){session_close(s);if(s->latency_fd>=0)close(s->latency_fd);g_free(s);}}

bool otg_ble_service_wait_idle(uid_t uid,const char *adapter)
{
    gint64 deadline=g_get_monotonic_time()+5000000;
    do {
        int fd=connect_service(uid,adapter);
        if(fd<0)return false;
        struct message reply;bool ok=request(fd,STATUS,0,NULL,0,&reply);close(fd);
        if(!ok)return false;
        if(reply.data[1])return true;
        g_usleep(10000);
    }while(g_get_monotonic_time()<deadline);
    return false;
}

static bool query_service(const char *adapter, uint16_t operation, uint16_t layout, struct message *reply)
{
    int fd=connect_service(getuid(),adapter);
    if (fd<0) return false;
    bool ok=request(fd,operation,layout,NULL,0,reply);
    close(fd);
    return ok;
}

int otg_ble_service_status(const char *adapter)
{
    char token[300]={0};
    otg_ble_verified_instance(token,sizeof(token));
    struct message reply;
    const bool wheel_peers=query_service(adapter,STATUS_WITH_LAYOUT,POINTER_LAYOUT_FLAGS | STATUS_READY_PEERS,&reply);
    const bool wheel=wheel_peers || query_service(adapter,STATUS_WITH_LAYOUT,POINTER_LAYOUT_FLAGS,&reply);
    const bool stylus_peers=!wheel && query_service(adapter,STATUS_WITH_LAYOUT,STYLUS_LAYOUT_FLAGS | STATUS_READY_PEERS,&reply);
    const bool stylus=wheel || stylus_peers || query_service(adapter,STATUS_WITH_LAYOUT,STYLUS_LAYOUT_FLAGS,&reply);
    const bool peers=wheel_peers || stylus_peers || (!stylus && query_service(adapter,STATUS_WITH_LAYOUT,TOUCH_HOVER_LAYOUT | STATUS_READY_PEERS,&reply));
    const bool hover=stylus || peers || query_service(adapter,STATUS_WITH_LAYOUT,TOUCH_HOVER_LAYOUT,&reply);
    if (!hover && !query_service(adapter,STATUS_WITH_LAYOUT,0,&reply) &&
        !query_service(adapter,STATUS,0,&reply)) {
        printf("{\"version\":2,\"available\":false,\"verifiedInstance\":\"%s\"}\n",token);
        return 1;
    }
    printf("{\"version\":2,\"available\":true,\"ready\":%s,\"idle\":%s,\"legacyHandles\":%s,\"directed\":%s,\"bleOnly\":%s,\"discovery\":%s,\"touchClicks\":%s,\"touchHover\":%s,\"stylusHover\":%s,\"wheelMouse\":%s,\"verifiedInstance\":\"%s\"",
           (reply.data[0]&STATUS_READY)?"true":"false",reply.data[1]?"true":"false",
           (reply.data[0]&STATUS_LEGACY_HANDLES)?"true":"false",
           (reply.data[0]&STATUS_DIRECTED)?"true":"false",
           (reply.data[0]&STATUS_BLE_ONLY)?"true":"false",
            (reply.data[0]&STATUS_DISCOVERY)?"true":"false",(reply.data[0]&STATUS_TOUCH)?"true":"false",
            hover?"true":"false",stylus?"true":"false",wheel?"true":"false",token);
    if (peers) {
        printf(",\"readyPeers\":[");
        for (unsigned i = 2; i < reply.size; i += 17)
            printf("%s\"%.17s\"", i == 2 ? "" : ",", (const char *)reply.data + i);
        printf("]");
    }
    struct message timing={0};
    if (query_service(adapter,STATUS_TIMING,0,&timing) && timing.size==8) {
        uint32_t interval_us=0;
        memcpy(&interval_us,timing.data+4,sizeof(interval_us));
        printf(",\"intervalTuning\":%s",timing.data[0]?"true":"false");
        if (interval_us>0) printf(",\"intervalUs\":%u",interval_us);
    }
    printf("}\n");
    return 0;
}

/* Old single-client supervisors use STATUS. New supervisors also check the
 * mode before changing the adapter for just one bridge. */
bool otg_ble_service_single_idle(uid_t uid,const char *adapter)
{
    if (!otg_ble_service_wait_idle(uid,adapter)) return false;
    int fd=connect_service(uid,adapter);
    if (fd<0) return false;
    struct message reply;
    bool ok=request(fd,STATUS_WITH_LAYOUT,0,NULL,0,&reply);
    close(fd);
    if (!ok) return otg_ble_service_wait_idle(uid,adapter); /* Pre-layout v2. */
    return reply.data[1] && !(reply.data[0]&STATUS_DIRECTED);
}

int otg_ble_service_stop(const char *adapter)
{
    char dir[128];
    struct sockaddr_un address;
    if (!socket_path(getuid(), adapter, dir, sizeof(dir), &address)) return 1;
    char *recovery=g_strdup_printf("%s/deskflow-bridge-ble-%s.state",recovery_base,adapter);

    int fd=connect_service(getuid(),adapter);
    struct message reply={0};
    bool ok=fd>=0 && request(fd,STOP_SERVICE,0,NULL,0,&reply);
    if(fd>=0)close(fd);
    if (!ok && reply.operation==REPLY) {
        g_free(recovery);
        fprintf(stderr,"ERROR: service busy, incompatible or cleanup incomplete; no stop performed\n");
        return 1;
    }
    /* A directed service exits after its last client detaches. In both that
     * case and an explicit stop, wait for teardown and any adapter restoration. */
    const gint64 deadline=g_get_monotonic_time()+12000000;
    struct stat st;
    do {
        if (lstat(address.sun_path,&st)<0 && errno==ENOENT &&
            lstat(recovery,&st)<0 && errno==ENOENT) {
            g_free(recovery);
            return 0;
        }
        g_usleep(50000);
    } while (g_get_monotonic_time()<deadline);
    g_free(recovery);
    fprintf(stderr,"ERROR: timed out waiting for Bluetooth service shutdown or adapter restoration (%s)\n",adapter);
    return 1;
}
