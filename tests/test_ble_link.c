/* Anonymous HCI fixtures and real Unix sockets; no Bluetooth/root access.
 * SPDX-License-Identifier: Apache-2.0 */
#include <sys/socket.h>
#include <unistd.h>
static int fake_socket(int domain,int type,int protocol);
static int fake_bind(int fd,const struct sockaddr *address,socklen_t length);
static int fake_setsockopt(int fd,int level,int option,const void *value,socklen_t length);
static int fake_close(int fd);
#define socket fake_socket
#define bind fake_bind
#define setsockopt fake_setsockopt
#define close fake_close
#include "../platform/linux/ble_link.c"
#undef socket
#undef bind
#undef setsockopt
#undef close
#include <stdlib.h>

#define CHECK(x) do {if(!(x)){fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);exit(1);}} while(0)
static int fail_stage,closed,filter_calls;
static int fake_socket(int domain,int type,int protocol)
{
    CHECK(domain==AF_BLUETOOTH && protocol==1);
    CHECK(type==(SOCK_RAW|SOCK_CLOEXEC|SOCK_NONBLOCK));
    if(fail_stage==1){errno=EPERM;return -1;}
    return 42;
}
static int fake_bind(int fd,const struct sockaddr *address,socklen_t length)
{
    struct {sa_family_t family;uint16_t index,channel;} expected={AF_BLUETOOTH,7,0};
    CHECK(fd==42 && length==sizeof(expected));
    CHECK(!memcmp(address,&expected,sizeof(expected)));
    if(fail_stage==2){errno=ENODEV;return -1;}
    return 0;
}
static int fake_setsockopt(int fd,int level,int option,const void *value,socklen_t length)
{
    struct {uint32_t type_mask,event_mask[2];uint16_t opcode;} filter;
    CHECK(fd==42 && level==0 && option==2);
    CHECK(length==sizeof(filter)); /* Includes native ABI padding, not 14. */
    memcpy(&filter,value,sizeof(filter));filter_calls++;
    CHECK(filter.type_mask==(1u<<4) && filter.opcode==0);
    CHECK(filter.event_mask[0]==((1u<<5)|(1u<<8)|(1u<<15)|(1u<<25)));
    CHECK(filter.event_mask[1]==(1u<<30));
    if(fail_stage==3){errno=EINVAL;return -1;}
    return 0;
}
static int fake_close(int fd){CHECK(fd==42);closed++;return 0;}

static void test_monitor_open(void)
{
    struct otg_ble_link *b=otg_ble_link_open(7,99,false);
    CHECK(b && b->index==7 && b->channel==99 && filter_calls==1);
    otg_ble_link_close(b);CHECK(closed==1);
    for(fail_stage=1;fail_stage<=3;fail_stage++) {
        int before=closed;
        CHECK(!otg_ble_link_open(7,99,false));
        CHECK(closed==before+(fail_stage!=1));
    }
    fail_stage=0;
}
static void connect_event_at(struct otg_ble_link *b,uint16_t handle,uint16_t interval,gint64 now)
{
    uint8_t event[34]={4,0x3e,31,10,0};set16(event+5,handle);
    event[7]=1;set16(event+27,interval);set16(event+31,500);
    link_event(b,event,sizeof(event),now);
    uint8_t encrypted[]={4,8,4,0,0,0,1};set16(encrypted+4,handle);
    link_event(b,encrypted,sizeof(encrypted),now);
}
static void connect_event(struct otg_ble_link *b,uint16_t handle,gint64 now)
{
    connect_event_at(b,handle,36,now);
}
static void drain_socket(int fd)
{
    uint8_t discard[64];
    while (recv(fd,discard,sizeof(discard),MSG_DONTWAIT)>0) {}
}
int main(void)
{
    test_monitor_open();
    int hci[2],ipc[2];
    CHECK(socketpair(AF_UNIX,SOCK_DGRAM|SOCK_NONBLOCK,0,hci)==0);
    CHECK(socketpair(AF_UNIX,SOCK_DGRAM|SOCK_NONBLOCK,0,ipc)==0);
    struct otg_ble_link *b=g_new0(struct otg_ble_link,1);b->hci=hci[0];b->channel=ipc[0];
    uint8_t packet[64];
    char message[64]={0};

    /* Initial settle delay avoids colliding with post-encryption LL traffic. */
    gint64 t=1000000;
    connect_event(b,2048,t);
    negotiate(b,t);CHECK(!b->waiting);
    b->ready=true;
    negotiate(b,t+BLE_INTERVAL_INITIAL_DELAY_US-1);CHECK(!b->waiting);
    CHECK(recv(hci[1],packet,sizeof(packet),0)<0);
    t+=BLE_INTERVAL_INITIAL_DELAY_US;
    negotiate(b,t);CHECK(b->waiting);
    ssize_t n=recv(hci[1],packet,sizeof(packet),0);
    CHECK(n==18 && get16(packet+1)==0x2013 && get16(packet+4)==2048);
    CHECK(get16(packet+6)==6 && get16(packet+8)==12 && get16(packet+12)==500);
    CHECK(recv(ipc[1],message,sizeof(message),0)>0);
    CHECK(!strcmp(message,"interval_us=45000\n"));
    uint8_t accepted[]={4,15,4,0,1,0x13,0x20};
    link_event(b,accepted,sizeof(accepted),t+1000);CHECK(b->waiting);
    CHECK(recv(ipc[1],message,sizeof(message),0)<0); /* No false success. */
    uint8_t updated[]={4,0x3e,10,3,0,0,8,6,0,0,0,0xf4,1};
    link_event(b,updated,sizeof(updated),t+2000);CHECK(!b->waiting);
    memset(message,0,sizeof(message));CHECK(recv(ipc[1],message,sizeof(message),0)>0);
    CHECK(!strcmp(message,"interval_us=7500\n"));

    /* Rollback schedules a 1s backoff retry rather than hammering immediately. */
    t+=50000;
    uint8_t rolled_back[]={4,0x3e,10,3,0,0,8,36,0,0,0,0xf4,1};
    link_event(b,rolled_back,sizeof(rolled_back),t);
    memset(message,0,sizeof(message));CHECK(recv(ipc[1],message,sizeof(message),0)>0);
    CHECK(!strcmp(message,"interval_us=45000\n"));
    negotiate(b,t+BLE_INTERVAL_RETRY_DELAY_US-1);CHECK(!b->waiting);
    CHECK(recv(hci[1],packet,sizeof(packet),0)<0);
    t+=BLE_INTERVAL_RETRY_DELAY_US;
    negotiate(b,t);CHECK(b->waiting);
    CHECK(recv(hci[1],packet,sizeof(packet),0)==18 && get16(packet+4)==2048);
    drain_socket(ipc[1]);

    /* Disconnect clears link and ready state. */
    uint8_t disconnected[]={4,5,4,0,0,8,19};
    link_event(b,disconnected,sizeof(disconnected),t+1000);CHECK(!b->ready && !b->links[2048].used);

    /* Transient statuses (0x23, 0x2a, 0x28, 0x0c) all enforce 1s backoff. */
    t+=10000;
    connect_event(b,2049,t);b->ready=true;
    t+=BLE_INTERVAL_INITIAL_DELAY_US;
    negotiate(b,t);
    CHECK(recv(hci[1],packet,sizeof(packet),0)==18 && get16(packet+4)==2049);
    uint8_t rejected_23[]={4,15,4,0x23,1,0x13,0x20};
    link_event(b,rejected_23,sizeof(rejected_23),t+1000);CHECK(!b->waiting);
    negotiate(b,t+1000+BLE_INTERVAL_RETRY_DELAY_US-1);CHECK(!b->waiting);
    CHECK(recv(hci[1],packet,sizeof(packet),0)<0);
    t+=1000+BLE_INTERVAL_RETRY_DELAY_US;
    negotiate(b,t);CHECK(b->waiting);
    CHECK(recv(hci[1],packet,sizeof(packet),0)==18 && get16(packet+4)==2049);

    /* LE Connection Update Complete 0x2a (Different Transaction Collision) backs off 1s. */
    uint8_t collision_2a[]={4,0x3e,10,3,0x2a,0,0,0,0,0,0,0,0};
    set16(collision_2a+5,2049);
    link_event(b,collision_2a,sizeof(collision_2a),t+1000);CHECK(!b->waiting);
    negotiate(b,t+1000+10000);CHECK(!b->waiting); /* No 10ms spin retry. */
    CHECK(recv(hci[1],packet,sizeof(packet),0)<0);
    t+=1000+BLE_INTERVAL_RETRY_DELAY_US;
    negotiate(b,t);CHECK(b->waiting);
    CHECK(recv(hci[1],packet,sizeof(packet),0)==18 && get16(packet+4)==2049);
    uint8_t retry_updated[]={4,0x3e,10,3,0,0,8,6,0,0,0,0xf4,1};
    set16(retry_updated+5,2049);
    link_event(b,retry_updated,sizeof(retry_updated),t+1000);CHECK(!b->waiting);
    CHECK(b->links[2049].attempts==0);

    /* Ambiguous peers in single-device mode remain untouched. */
    connect_event(b,2050,t+2000);b->ready=true;
    negotiate(b,t+2000+BLE_INTERVAL_INITIAL_DELAY_US);
    CHECK(recv(hci[1],packet,sizeof(packet),0)<0);
    drain_socket(ipc[1]);

    /* Non-retryable failure status stops immediately instead of spinning. */
    struct otg_ble_link *nr=g_new0(struct otg_ble_link,1);
    nr->hci=hci[0];nr->channel=ipc[0];nr->multi=true;
    t+=100000;
    connect_event(nr,2060,t);
    t+=BLE_INTERVAL_INITIAL_DELAY_US;
    negotiate(nr,t);CHECK(nr->waiting);
    CHECK(recv(hci[1],packet,sizeof(packet),0)==18 && get16(packet+4)==2060);
    uint8_t unsupported[]={4,0x3e,10,3,0x11,0,0,0,0,0,0,0,0};
    set16(unsupported+5,2060);
    link_event(nr,unsupported,sizeof(unsupported),t+1000);CHECK(!nr->waiting);
    negotiate(nr,t+1000+10000);CHECK(!nr->waiting);
    negotiate(nr,t+1000+BLE_INTERVAL_RETRY_DELAY_US*5);CHECK(!nr->waiting);
    CHECK(recv(hci[1],packet,sizeof(packet),0)<0);

    /* 0x0c (Command Disallowed) and 0x28 (Instant Passed) are retryable with backoff. */
    CHECK(retryable_status(0x0c) && retryable_status(0x23) &&
          retryable_status(0x28) && retryable_status(0x2a) &&
          !retryable_status(0x11));

    /* A link already at target (7.5ms, latency=0) publishes once without requesting 0x2013. */
    drain_socket(ipc[1]);
    connect_event_at(nr,2061,6,t+2000);
    negotiate(nr,t+2000);CHECK(!nr->waiting);
    CHECK(recv(hci[1],packet,sizeof(packet),0)<0);
    memset(message,0,sizeof(message));CHECK(recv(ipc[1],message,sizeof(message),0)>0);
    CHECK(!strcmp(message,"interval_us=7500;handle=2061\n"));
    negotiate(nr,t+3000);
    CHECK(recv(ipc[1],message,sizeof(message),0)<0); /* Published once. */
    g_free(nr);

    /* Multi-device independent links respect initial settle delay. */
    drain_socket(ipc[1]);
    struct otg_ble_link *multi=g_new0(struct otg_ble_link,1);
    multi->hci=hci[0];multi->channel=ipc[0];multi->multi=true;
    t+=500000;
    connect_event(multi,2051,t);connect_event(multi,2052,t);
    negotiate(multi,t);CHECK(!multi->waiting);
    t+=BLE_INTERVAL_INITIAL_DELAY_US;
    negotiate(multi,t);CHECK(multi->waiting);
    CHECK(recv(hci[1],packet,sizeof(packet),0)==18 && get16(packet+4)==2051);
    memset(message,0,sizeof(message));CHECK(recv(ipc[1],message,sizeof(message),0)>0);
    CHECK(!strcmp(message,"interval_us=45000;handle=2051\n"));
    g_free(multi);
    close(hci[0]);close(hci[1]);close(ipc[0]);close(ipc[1]);g_free(b);
    puts("PASS: native HCI request, settle delay, 0x2a/0x23 backoff, non-retryable stop, target publish and peer ambiguity");
    return 0;
}
