/* Deskflow Bridge private GUI control stream. SPDX-License-Identifier: Apache-2.0 */
#include "ble_control.h"
#include <string.h>

static unsigned number(const char *text, unsigned max)
{
    unsigned value = 0;
    if (!*text) return 0;
    for (; *text; ++text) {
        if (*text < '0' || *text > '9' || value > max / 10) return 0;
        value = value * 10 + (unsigned)(*text - '0');
        if (value > max) return 0;
    }
    return value;
}

static bool command(struct otg_ble_control *c)
{
    if (!strcmp(c->line, "stop")) { c->stop = true; return true; }
    if (!strcmp(c->line, "pause")) {
        if (c->phase == OTG_BLE_ACTIVE) c->phase = OTG_BLE_PAUSING;
        return true;
    }
    char *fields[13] = {0}, *p = c->line;
    for (unsigned i = 0; i < 13; ++i) {
        fields[i] = p;
        char *tab = strchr(p, '\t');
        if (!tab) { if (i < 5) return false; break; }
        if (i == 12) return false;
        *tab = 0; p = tab + 1;
    }
    const bool discover = !strcmp(fields[0], "discover");
    const bool attach = !strcmp(fields[0], "attach");
    const bool legacy_attach = attach && (!fields[6] || (!fields[7] && !strcmp(fields[6], "per-axis")));
    if (attach) {
        if (!c->discover || c->attached || c->phase != OTG_BLE_ACTIVE) return false;
    } else if ((!discover && strcmp(fields[0], "resume")) || c->phase != OTG_BLE_IDLE) {
        return false;
    }
    if (!*fields[1] || strlen(fields[1]) >= sizeof(c->host) ||
        !*fields[3] || strlen(fields[3]) >= sizeof(c->name)) return false;
    for (const char *n = fields[3]; *n; ++n)
        if (!((*n >= 'a' && *n <= 'z') || (*n >= 'A' && *n <= 'Z') ||
              (*n >= '0' && *n <= '9') || *n == '_' || *n == '.' || *n == '-')) return false;
    unsigned port = number(fields[2], 65535), width = number(fields[4], 32767),
             height = number(fields[5], 32767);
    if (!legacy_attach && (!fields[6] || (strcmp(fields[6], "normal") && strcmp(fields[6], "home")))) return false;
    if (!port || !width || !height ||
        (fields[7] && strcmp(fields[7], "normal") && strcmp(fields[7], "back")) ||
        (fields[8] && strcmp(fields[8], "normal") && strcmp(fields[8], "swipe-up") &&
            strcmp(fields[8], "swipe-down")) ||
        (fields[9] && strcmp(fields[9], "normal") && strcmp(fields[9], "swipe-up") &&
            strcmp(fields[9], "swipe-down")) ||
        (fields[10] && (!*fields[10] || !number(fields[10], 100))) ||
        (fields[11] && (!*fields[11] || number(fields[11], 1000) < 100)) ||
        (fields[12] && strcmp(fields[12], "per-axis"))) return false;
    strcpy(c->host, fields[1]); strcpy(c->name, fields[3]);
    c->port = port; c->width = width; c->height = height;
    c->attached = attach;
    c->discover = discover;
    c->phase = OTG_BLE_ACTIVE;
    if (legacy_attach) {
        c->absolute_per_axis = fields[6] != NULL;
        return true;
    }
    c->middle_button_home = !strcmp(fields[6], "home");
    c->right_button_back = fields[7] && !strcmp(fields[7], "back");
    c->side_button_1_action = fields[8] && !strcmp(fields[8], "swipe-up") ? 1 :
                              fields[8] && !strcmp(fields[8], "swipe-down") ? 2 : 0;
    c->side_button_2_action = fields[9] && !strcmp(fields[9], "swipe-up") ? 1 :
                              fields[9] && !strcmp(fields[9], "swipe-down") ? 2 : 0;
    c->side_swipe_distance_percent = fields[10] ? number(fields[10], 100) : 17;
    c->sensitivity_centi = fields[11] ? number(fields[11], 1000) : 100;
    c->absolute_per_axis = fields[12] != NULL;
    return true;
}

bool otg_ble_control_feed(struct otg_ble_control *c, const char *bytes, size_t size)
{
    for (size_t i = 0; i < size; ++i) {
        unsigned char b = (unsigned char)bytes[i];
        if (b == '\n') {
            c->line[c->used] = 0;
            if (!command(c)) return false;
            c->used = 0;
            if (c->stop) return true;
        } else {
            if ((b < 32 && b != '\t') || b == 127 || c->used + 1 >= sizeof(c->line)) return false;
            c->line[c->used++] = (char)b;
        }
    }
    return true;
}
