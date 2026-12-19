#include "platform/shortcut.h"
#include "services/i18n.h"
#include "ui_model.h"
#include <stdio.h>
#include <string.h>
#if NSL_TEST_FORCE_1080
#define UI_APP_VERSION NSL_APP_VERSION " [1080p TEST]"
#else
#define UI_APP_VERSION NSL_APP_VERSION
#endif
static void text(sl_layout *l, int x, int y, int size, const char *s) {
    if (l->label_count == 16)
        return;
    sl_label *t = &l->labels[l->label_count++];
    t->x = x;
    t->y = y;
    t->size = size;
    snprintf(t->text, sizeof(t->text), "%s", s);
}
static sl_control_kind control_kind(sl_action action) {
    switch (action) {
    case SL_SOUND:
    case SL_FEC:
    case SL_HEVC:
    case SL_SHOW_STATS:
    case SL_ADAPTIVE_BITRATE:
    case SL_AUTO_RECONNECT:
    case SL_UPDATE_CHECK:
        return SL_CONTROL_TOGGLE;
    case SL_SET_QUALITY:
    case SL_SET_RESOLUTION:
    case SL_SET_BANDWIDTH:
    case SL_SET_AUDIO_BUFFER:
    case SL_SET_CODEC:
    case SL_SET_LANGUAGE:
    case SL_SET_GUIDE_KEY:
        return SL_CONTROL_RADIO;
    case SL_OPEN_QUALITY:
    case SL_OPEN_RESOLUTION:
    case SL_OPEN_BANDWIDTH:
    case SL_OPEN_AUDIO_BUFFER:
    case SL_OPEN_CODEC:
    case SL_OPEN_LANGUAGE:
    case SL_OPEN_GUIDE_KEY:
    case SL_OPEN_SETTINGS:
    case SL_OPEN_AV_SETTINGS:
    case SL_OPEN_NETWORK_SETTINGS:
    case SL_OPEN_HOST_SETTINGS:
    case SL_OPEN_APP_SETTINGS:
    case SL_OPEN_ADD:
    case SL_OPEN_REMOTE_PAIR:
    case SL_OPEN_MANUAL:
        return SL_CONTROL_SUBMENU;
    case SL_SKIP_UPDATE:
        return SL_CONTROL_CHECKBOX;
    default:
        return SL_CONTROL_ACTION;
    }
}
static void button(sl_layout *l, int id, int x, int y, int w, int h, const char *s, sl_action a,
                   int arg, bool primary) {
    if (l->count == 48)
        return;
    sl_control *c = &l->controls[l->count++];
    *c = (sl_control){.id = id,
                      .x = x,
                      .y = y,
                      .w = w,
                      .h = h,
                      .action = a,
                      .arg = arg,
                      .primary = primary,
                      .kind = control_kind(a)};
    snprintf(c->label, sizeof(c->label), "%s", s);
}
static bool settings_page(const sl_ui_model *m) {
    switch (m->page) {
    case SL_SETTINGS:
    case SL_AV_SETTINGS:
    case SL_NETWORK_SETTINGS:
    case SL_HOST_SETTINGS:
    case SL_APP_SETTINGS:
    case SL_STREAM_SETTINGS:
    case SL_QUALITY:
    case SL_RESOLUTION:
    case SL_BANDWIDTH:
    case SL_AUDIO_BUFFER:
    case SL_CODEC:
    case SL_LANGUAGE:
    case SL_GUIDE_KEY:
    case SL_MENU:
        return true;
    default:
        return false;
    }
}
static bool settings_choice(const sl_ui_model *m) {
    return m->page == SL_QUALITY || m->page == SL_RESOLUTION || m->page == SL_BANDWIDTH ||
           m->page == SL_AUDIO_BUFFER || m->page == SL_CODEC || m->page == SL_LANGUAGE ||
           m->page == SL_GUIDE_KEY;
}
static void row(sl_layout *l, int n, const char *s, sl_action a, int arg) {
    button(l, 100 + n, 320, 205 + n * 88, 640, 72, s, a, arg, false);
}
static void value_row(sl_layout *l, int n, const char *label, sl_action action, const char *value) {
    row(l, n, label, action, 0);
    snprintf(l->controls[l->count - 1].value, sizeof(l->controls[0].value), "%s", value);
}
static void center(sl_layout *l, int y, int size, const char *s) {
    text(l, 64, y, size, s);
    l->labels[l->label_count - 1].center = true;
}
void sl_ui_layout(sl_ui_model *m) {
    sl_layout *l = &m->layout;
    memset(l, 0, sizeof(*l));
    sl_host_registry *r = &m->store.registry;
    bool adding = sl_ui_adding_host(m);
    sl_host *h =
        !adding && r->selected >= 0 && r->selected < r->count ? &r->hosts[r->selected] : NULL;
    l->fullscreen = m->streaming;
    bool connecting = m->page == SL_CONNECTING || m->page == SL_NETWORK_TEST ||
                      m->page == SL_SAVING ||
                      (m->page == SL_PAIRING && !sl_ui_pair_prompt_visible(m));
    l->dialog = m->page != SL_HOME && m->page != SL_STREAM && !connecting;
    if (m->page == SL_HOME) {
        if (adding) {
            int found = 0;
            for (int i = 0; i < r->count && found < 4; ++i) {
                const sl_host *fh = &r->hosts[i];
                if (fh->paired || !sl_host_online(fh, m->now))
                    continue;
                const char *label = fh->name[0] ? fh->name : fh->address;
                button(l, 50 + found, 90, 296 + found * 58, 1100, 52, label, SL_CONNECT_HOST, i,
                       false);
                ++found;
            }
            if (found) {
                button(l, 31, 120, 538, 500, 54, sl_tr(SL_T_ENTER_IP), SL_OPEN_MANUAL, 0, false);
                button(l, 30, 660, 538, 500, 54, sl_tr(SL_T_SHOW_PAIR_CODE), SL_OPEN_REMOTE_PAIR,
                       0, false);
                if (!m->cloud_ready)
                    l->controls[l->count - 1].disabled = true;
                button(l, 5, 50, 604, 220, 54,
                       r->count ? sl_tr(SL_T_BACK_KEY) : sl_tr(SL_T_EXIT_KEY), SL_BACK, 0, false);
            } else {
                button(l, 31, 340, 310, 600, 72, sl_tr(SL_T_ENTER_IP), SL_OPEN_MANUAL, 0, false);
                button(l, 30, 340, 402, 600, 72, sl_tr(SL_T_SHOW_PAIR_CODE), SL_OPEN_REMOTE_PAIR, 0,
                       false);
                if (!m->cloud_ready)
                    l->controls[l->count - 1].disabled = true;
                button(l, 5, 50, 596, 220, 64,
                       r->count ? sl_tr(SL_T_BACK_KEY) : sl_tr(SL_T_EXIT_KEY), SL_BACK, 0, false);
            }
        } else {
            /* Drawn by the renderer as the original Android MainPanel. */
            button(l, 30, 50, 218, 315, 210, sl_tr(SL_T_START_PLAYING), SL_START, 0, true);
            button(l, 3, 1134, 50, 96, 96, sl_tr(SL_T_SETTINGS), SL_OPEN_SETTINGS, 0, false);
            button(l, 10, 405, 203, 625, 80, "", SL_NEXT_HOST, 0, false);
        }
    } else if (m->page == SL_STREAM) {
        /* Full video, no persistent local touch target. */
    } else if (connecting) {
        snprintf(l->title, sizeof(l->title), sl_tr(SL_T_APP_TITLE), UI_APP_VERSION);
        center(l, 276, 44, sl_tr(m->page == SL_NETWORK_TEST ? SL_T_NETWORK_TEST : SL_T_CONNECTING));
        center(l, 354, 30, m->intent.host.name[0] ? m->intent.host.name : m->intent.text);
        if (m->page == SL_NETWORK_TEST) {
            char progress[160];
            if (m->network_test.phase == SL_TEST_REQUESTING)
                snprintf(progress, sizeof(progress), "%s", sl_tr(SL_T_TEST_REQUESTING));
            else if (m->network_test.bandwidth_test)
                snprintf(progress, sizeof(progress), sl_tr(SL_T_TEST_RATE),
                         m->network_test.target_kbps / 1000.0);
            else
                snprintf(progress, sizeof(progress), sl_tr(SL_T_TEST_PROGRESS),
                         m->network_test.progress > 100 ? 100.0 : m->network_test.progress);
            center(l, 480, 28, progress);
        }
        button(l, 9, 40, 632, 180, 64, sl_tr(SL_T_CANCEL_KEY), SL_BACK, 0, false);
    } else {
        switch (m->page) {
        case SL_MENU:
            strcpy(l->title, sl_tr(SL_T_STREAM_MENU));
            row(l, 0, sl_tr(SL_T_RESUME), SL_BACK, 0);
            row(l, 1, sl_tr(SL_T_SETTINGS), SL_OPEN_SETTINGS, 0);
            row(l, 2, sl_tr(SL_T_END_GAME), SL_OPEN_END_GAME, 0);
            row(l, 3, sl_tr(SL_T_DISCONNECT), SL_OPEN_DISCONNECT, 0);
            break;
        case SL_STREAM_SETTINGS: {
            strcpy(l->title, sl_tr(SL_T_STREAM_SETTINGS));
            const sl_text_id qualities[] = {SL_T_BALANCED, SL_T_FAST, SL_T_SHARP};
            value_row(l, 0, sl_tr(SL_T_QUALITY), SL_OPEN_QUALITY,
                      sl_tr(qualities[m->store.quality <= 2 ? m->store.quality : 0]));
            char rate[80];
            if (m->store.bitrate_kbps == UINT32_MAX)
                snprintf(rate, sizeof(rate), "%s", sl_tr(SL_T_BANDWIDTH_AUTO));
            else if (!m->store.bitrate_kbps)
                snprintf(rate, sizeof(rate), "%s", sl_tr(SL_T_BANDWIDTH_UNLIMITED));
            else
                snprintf(rate, sizeof(rate), "%g Mbps", m->store.bitrate_kbps / 1000.0);
            value_row(l, 1, sl_tr(SL_T_BANDWIDTH), SL_OPEN_BANDWIDTH, rate);
            row(l, 2, sl_tr(SL_T_SOUND), SL_SOUND, 0);
            row(l, 3, sl_tr(SL_T_ERROR_CORRECTION), SL_FEC, 0);
            const char *codec = m->store.video_codec == 1 ? sl_tr(SL_T_CODEC_H264)
                              : m->store.video_codec == 2 ? sl_tr(SL_T_CODEC_HEVC)
                                                          : sl_tr(SL_T_CODEC_AUTO);
            value_row(l, 4, sl_tr(SL_T_CODEC), SL_OPEN_CODEC, codec);
            const char *buffer = m->store.audio_buffer == 0 ? sl_tr(SL_T_AUDIO_BUFFER_LOW)
                                 : m->store.audio_buffer == 2 ? sl_tr(SL_T_AUDIO_BUFFER_HIGH)
                                                              : sl_tr(SL_T_AUDIO_BUFFER_NORMAL);
            value_row(l, 5, sl_tr(SL_T_AUDIO_BUFFER), SL_OPEN_AUDIO_BUFFER, buffer);
            break;
        }
        case SL_NETWORK_RESULT: {
            strcpy(l->title, sl_tr(SL_T_TEST_RESULT));
            char line[192];
            if (m->network_test.bandwidth_test)
                snprintf(line, sizeof(line), sl_tr(SL_T_TEST_RATE),
                         m->network_test.previous_target_kbps / 1000.0);
            else
                snprintf(line, sizeof(line), sl_tr(SL_T_TEST_LOSS), m->network_test.loss_percent);
            text(l, 320, 226, 30, line);
            snprintf(line, sizeof(line), sl_tr(SL_T_TEST_TIMING), m->network_test.mean_ms,
                     m->network_test.deviation_ms);
            text(l, 320, 294, 26, line);
            button(l, 103, 304, 536, 300, 64, sl_tr(SL_T_TEST_APPLY), SL_TEST_APPLY, 0, true);
            button(l, 104, 664, 536, 300, 64, sl_tr(SL_T_TEST_KEEP), SL_TEST_DECIDE, 0, false);
            l->controls[l->count - 2].disabled = !m->network_test.recommendation;
            m->focus = m->network_test.recommendation ? 103 : 104;
            break;
        }
        case SL_SHORTCUT:
            strcpy(l->title, sl_tr(SL_T_SHORTCUT_QUESTION));
            text(l, 320, 272, 28, sl_tr(SL_T_SHORTCUT_DESCRIPTION));
            text(l, 320, 344, 24, SL_SHORTCUT_PATH);
            row(l, 3, sl_tr(SL_T_SHORTCUT_INSTALL), SL_CONFIRM_SHORTCUT, 0);
            break;
        case SL_INSTALLING:
            strcpy(l->title, sl_tr(SL_T_SHORTCUT_INSTALLING));
            break;
        case SL_INSTALL_RESULT:
            strcpy(l->title, sl_tr(SL_T_SHORTCUT_RESULT));
            text(l, 320, 264, 28, m->error);
            text(l, 320, 360, 24, SL_SHORTCUT_PATH);
            break;
        case SL_UPDATE: {
            char line[192];
            strcpy(l->title, sl_tr(SL_T_UPDATE_QUESTION));
            snprintf(line, sizeof(line), sl_tr(SL_T_UPDATE_DESCRIPTION), m->update_version,
                     NSL_SEMANTIC_VERSION);
            /* Two lines each; the strings break explicitly (no word wrap). */
            text(l, 320, 264, 28, line);
            text(l, 320, 336, 24, sl_tr(SL_T_UPDATE_RESTART));
            row(l, 3, sl_tr(m->skip_update ? SL_T_UPDATE_IGNORE : SL_T_UPDATE_INSTALL),
                SL_CONFIRM_UPDATE, 0);
            button(l, 104, 320, 396, 640, 64, sl_tr(SL_T_UPDATE_IGNORE_VERSION), SL_SKIP_UPDATE,
                   0, false);
            break;
        }
        case SL_UPDATING:
            strcpy(l->title, sl_tr(SL_T_UPDATE_INSTALLING));
            break;
        case SL_UPDATE_RESULT:
            strcpy(l->title, sl_tr(SL_T_UPDATE_RESULT));
            text(l, 320, 264, 28, m->error);
            row(l, 3, m->update_succeeded ? sl_tr(SL_T_EXIT) : sl_tr(SL_T_RETRY),
                m->update_succeeded ? SL_FINISH_UPDATE : SL_CONFIRM_UPDATE, 0);
            break;
        case SL_SETTINGS:
            strcpy(l->title, sl_tr(SL_T_SETTINGS));
            row(l, 0, sl_tr(SL_T_AV_SETTINGS), SL_OPEN_AV_SETTINGS, 0);
            row(l, 1, sl_tr(SL_T_NETWORK_SETTINGS), SL_OPEN_NETWORK_SETTINGS, 0);
            row(l, 2, sl_tr(SL_T_HOST_SETTINGS), SL_OPEN_HOST_SETTINGS, 0);
            row(l, 3, sl_tr(SL_T_APP_SETTINGS), SL_OPEN_APP_SETTINGS, 0);
            break;
        case SL_AV_SETTINGS: {
            strcpy(l->title, sl_tr(SL_T_AV_SETTINGS));
            const sl_text_id qualities[] = {SL_T_BALANCED, SL_T_FAST, SL_T_SHARP};
            value_row(l, 0, sl_tr(SL_T_QUALITY), SL_OPEN_QUALITY,
                      sl_tr(qualities[m->store.quality <= 2 ? m->store.quality : 0]));
            value_row(l, 1, sl_tr(SL_T_RESOLUTION), SL_OPEN_RESOLUTION,
                      m->resolution == SL_RESOLUTION_1080  ? "1080p"
                      : m->resolution == SL_RESOLUTION_720 ? "720p"
                                                           : sl_tr(SL_T_RESOLUTION_AUTO));
            row(l, 2, sl_tr(SL_T_SOUND), SL_SOUND, 0);
            const char *codec = m->store.video_codec == 1 ? sl_tr(SL_T_CODEC_H264)
                              : m->store.video_codec == 2 ? sl_tr(SL_T_CODEC_HEVC)
                                                          : sl_tr(SL_T_CODEC_AUTO);
            value_row(l, 3, sl_tr(SL_T_CODEC), SL_OPEN_CODEC, codec);
            const char *ab = m->store.audio_buffer == 0 ? sl_tr(SL_T_AUDIO_BUFFER_LOW)
                           : m->store.audio_buffer == 2 ? sl_tr(SL_T_AUDIO_BUFFER_HIGH)
                                                        : sl_tr(SL_T_AUDIO_BUFFER_NORMAL);
            value_row(l, 4, sl_tr(SL_T_AUDIO_BUFFER), SL_OPEN_AUDIO_BUFFER, ab);
            break;
        }
        case SL_NETWORK_SETTINGS: {
            strcpy(l->title, sl_tr(SL_T_NETWORK_SETTINGS));
            char rate[80];
            if (m->store.bitrate_kbps == UINT32_MAX)
                snprintf(rate, sizeof(rate), "%s", sl_tr(SL_T_BANDWIDTH_AUTO));
            else if (!m->store.bitrate_kbps)
                snprintf(rate, sizeof(rate), "%s", sl_tr(SL_T_BANDWIDTH_UNLIMITED));
            else
                snprintf(rate, sizeof(rate), "%g Mbps", m->store.bitrate_kbps / 1000.0);
            value_row(l, 0, sl_tr(SL_T_BANDWIDTH), SL_OPEN_BANDWIDTH, rate);
            row(l, 1, sl_tr(SL_T_ERROR_CORRECTION), SL_FEC, 0);
            row(l, 2, sl_tr(SL_T_ADAPTIVE_BITRATE), SL_ADAPTIVE_BITRATE, 0);
            row(l, 3, sl_tr(SL_T_AUTO_RECONNECT), SL_AUTO_RECONNECT, 0);
            row(l, 4, sl_tr(SL_T_NETWORK_TEST), SL_RUN_NETWORK_TEST, 0);
            l->controls[l->count - 1].disabled = !h || !sl_host_online(h, m->now);
            break;
        }
        case SL_HOST_SETTINGS:
            strcpy(l->title, sl_tr(SL_T_HOST_SETTINGS));
            row(l, 0, sl_tr(SL_T_MANUAL), SL_OPEN_ADD, 0);
            row(l, 1, sl_tr(SL_T_REMOVE_PC), SL_OPEN_FORGET, 0);
            row(l, 2, sl_tr(SL_T_HOST_EDIT), SL_OPEN_HOST_EDIT, 0);
            row(l, 3, sl_tr(SL_T_HOST_REFRESH), SL_REFRESH_HOSTS, 0);
            row(l, 4, sl_tr(SL_T_HOST_MOVE_UP), SL_MOVE_HOST_UP, 0);
            row(l, 5, sl_tr(SL_T_HOST_MOVE_DOWN), SL_MOVE_HOST_DOWN, 0);
            l->controls[l->count - 5].disabled = !h;
            l->controls[l->count - 4].disabled = !h;
            l->controls[l->count - 3].disabled = !h;
            l->controls[l->count - 2].disabled = !h || r->selected <= 0;
            l->controls[l->count - 1].disabled = !h || r->selected >= r->count - 1;
            if (h)
                snprintf(l->controls[l->count - 3].value,
                         sizeof(l->controls[0].value), "%s",
                         sl_host_online(h, m->now) ? sl_tr(SL_T_ONLINE) : sl_tr(SL_T_OFFLINE));
            break;
        case SL_APP_SETTINGS:
            strcpy(l->title, sl_tr(SL_T_APP_SETTINGS));
            value_row(l, 0, sl_tr(SL_T_LANGUAGE), SL_OPEN_LANGUAGE,
                      sl_tr(sl_i18n_language() == SL_LANG_RU ? SL_T_RUSSIAN
                            : sl_i18n_language() == SL_LANG_EN  ? SL_T_ENGLISH
                                                                : SL_T_SYSTEM_LANGUAGE));
            value_row(l, 1, sl_tr(SL_T_GUIDE_KEY), SL_OPEN_GUIDE_KEY,
                      sl_tr(m->guide_key == SL_GUIDE_KEY_CAPTURE ? SL_T_GUIDE_KEY_CAPTURE
                                                               : SL_T_GUIDE_KEY_OFF));
            row(l, 2, sl_tr(SL_T_UPDATE_CHECK), SL_UPDATE_CHECK, 0);
            break;
        case SL_GUIDE_KEY:
            strcpy(l->title, sl_tr(SL_T_GUIDE_KEY));
            row(l, 0, sl_tr(SL_T_GUIDE_KEY_OFF), SL_SET_GUIDE_KEY, SL_GUIDE_KEY_OFF);
            row(l, 1, sl_tr(SL_T_GUIDE_KEY_CAPTURE), SL_SET_GUIDE_KEY, SL_GUIDE_KEY_CAPTURE);
            break;
        case SL_LANGUAGE:
            strcpy(l->title, sl_tr(SL_T_LANGUAGE));
            row(l, 0, sl_tr(SL_T_SYSTEM_LANGUAGE), SL_SET_LANGUAGE, SL_LANG_SYSTEM);
            row(l, 1, sl_tr(SL_T_RUSSIAN), SL_SET_LANGUAGE, SL_LANG_RU);
            row(l, 2, sl_tr(SL_T_ENGLISH), SL_SET_LANGUAGE, SL_LANG_EN);
            break;
        case SL_BANDWIDTH:
            if (!sl_bitrate_valid(m->store.bitrate_kbps)) {
                char rate[96];
                int32_t value = (int32_t)m->store.bitrate_kbps;
                if (value == -1)
                    snprintf(rate, sizeof(rate), "%s", sl_tr(SL_T_BANDWIDTH_AUTO));
                else if (value == 0)
                    snprintf(rate, sizeof(rate), "%s", sl_tr(SL_T_BANDWIDTH_UNLIMITED));
                else
                    snprintf(rate, sizeof(rate), "%d kbps", value);
                text(l, 320, 126, 24, rate);
            }
            strcpy(l->title, sl_tr(SL_T_BANDWIDTH));
            row(l, 0, "4 Mbps", SL_SET_BANDWIDTH, 4000);
            row(l, 1, "6 Mbps", SL_SET_BANDWIDTH, 6000);
            row(l, 2, "10 Mbps", SL_SET_BANDWIDTH, 10000);
            row(l, 3, "20 Mbps", SL_SET_BANDWIDTH, 20000);
            row(l, 4, "30 Mbps", SL_SET_BANDWIDTH, 30000);
            row(l, 5, "40 Mbps", SL_SET_BANDWIDTH, 40000);
            row(l, 6, "50 Mbps", SL_SET_BANDWIDTH, 50000);
            row(l, 7, sl_tr(SL_T_BANDWIDTH_AUTO), SL_SET_BANDWIDTH, -1);
            row(l, 8, sl_tr(SL_T_BANDWIDTH_UNLIMITED), SL_SET_BANDWIDTH, 0);
            break;
        case SL_QUALITY:
            strcpy(l->title, sl_tr(SL_T_QUALITY));
            row(l, 0, sl_tr(SL_T_BALANCED), SL_SET_QUALITY, 0);
            row(l, 1, sl_tr(SL_T_FAST), SL_SET_QUALITY, 1);
            row(l, 2, sl_tr(SL_T_SHARP), SL_SET_QUALITY, 2);
            break;
        case SL_RESOLUTION:
            strcpy(l->title, sl_tr(SL_T_RESOLUTION));
            row(l, 0, sl_tr(SL_T_RESOLUTION_AUTO), SL_SET_RESOLUTION, SL_RESOLUTION_AUTO);
            row(l, 1, "720p", SL_SET_RESOLUTION, SL_RESOLUTION_720);
            row(l, 2, "1080p", SL_SET_RESOLUTION, SL_RESOLUTION_1080);
            break;
        case SL_CODEC:
            strcpy(l->title, sl_tr(SL_T_CODEC));
            row(l, 0, sl_tr(SL_T_CODEC_AUTO), SL_SET_CODEC, 0);
            row(l, 1, sl_tr(SL_T_CODEC_H264), SL_SET_CODEC, 1);
            row(l, 2, sl_tr(SL_T_CODEC_HEVC), SL_SET_CODEC, 2);
            break;
        case SL_AUDIO_BUFFER:
            strcpy(l->title, sl_tr(SL_T_AUDIO_BUFFER));
            row(l, 0, sl_tr(SL_T_AUDIO_BUFFER_LOW), SL_SET_AUDIO_BUFFER, 0);
            row(l, 1, sl_tr(SL_T_AUDIO_BUFFER_NORMAL), SL_SET_AUDIO_BUFFER, 1);
            row(l, 2, sl_tr(SL_T_AUDIO_BUFFER_HIGH), SL_SET_AUDIO_BUFFER, 2);
            break;
        case SL_PAIRING:
        case SL_SAVING:
            strcpy(l->title, m->page == SL_SAVING ? sl_tr(SL_T_SAVING_PAIR) : sl_tr(SL_T_PAIR_PC));
            text(l, 320, 240, 30, sl_tr(SL_T_ENTER_PAIR_CODE));
            center(l, 330, 72, m->pairing_code[0] ? m->pairing_code : "····");
            break;
        case SL_CONNECTING:
            strcpy(l->title, sl_tr(SL_T_CONNECTING));
            text(l, 320, 282, 36, m->intent.host.name[0] ? m->intent.host.name : m->intent.text);
            text(l, 320, 360, 28, sl_tr(SL_T_WAIT_VIDEO));
            break;
        case SL_STOPPING:
            strcpy(l->title, sl_tr(m->ending_game ? SL_T_ENDING_GAME : SL_T_DISCONNECTING));
            if (m->ending_game) {
                button(l, 9, 320, 596, 640, 64, sl_tr(SL_T_STOP_WAITING_KEY), SL_BACK, 0, false);
            }
            break;
        case SL_CLOSING:
            strcpy(l->title, sl_tr(SL_T_EXITING));
            break;
        case SL_PIN:
        case SL_MANUAL: {
            bool pin = m->page == SL_PIN;
            strcpy(l->title, pin ? sl_tr(SL_T_SECURITY_PIN) : sl_tr(SL_T_PC_IP));
            text(l, 320, 204, 36,
                 m->input[0] ? m->input
                 : pin       ? sl_tr(SL_T_ENTER_PIN)
                             : sl_tr(SL_T_IP_EXAMPLE));
            for (int i = 0; i < 12; ++i) {
                int digit = i < 9 ? '1' + i : i == 9 ? '.' : i == 10 ? '0' : 0;
                if (pin && i == 9)
                    continue;
                char label[32] = {digit ? digit : 0, 0};
                if (!digit)
                    strcpy(label, sl_tr(SL_T_DELETE));
                button(l, 200 + i, 320 + (i % 3) * 136, 274 + (i / 3) * 72,
                       i == 11 ? 160 : 120, 64, label, digit ? SL_DIGIT : SL_ERASE, digit,
                       false);
            }
            button(l, 220, 760, 274, 200, 136, sl_tr(SL_T_CONFIRM), SL_SUBMIT, 0, true);
            break;
        }
        case SL_END_GAME:
            strcpy(l->title, sl_tr(SL_T_END_GAME_QUESTION));
            text(l, 320, 236, 30, sl_tr(SL_T_END_GAME_EXPLANATION));
            row(l, 2, sl_tr(SL_T_END_GAME_CONFIRM), SL_CONFIRM_END_GAME, 0);
            break;
        case SL_DISCONNECT:
            strcpy(l->title, sl_tr(SL_T_DISCONNECT_QUESTION));
            text(l, 320, 236, 30, sl_tr(SL_T_GAME_CONTINUES));
            row(l, 2, sl_tr(SL_T_DISCONNECT), SL_CONFIRM_STOP, 0);
            break;
        case SL_FORGET:
            strcpy(l->title, sl_tr(SL_T_REMOVE_QUESTION));
            text(l, 320, 236, 30, sl_tr(SL_T_REMOVE_EXPLANATION));
            row(l, 2, sl_tr(SL_T_REMOVE), SL_CONFIRM_FORGET, 0);
            break;
        case SL_EXIT:
            strcpy(l->title, sl_tr(SL_T_EXIT_QUESTION));
            row(l, 1, sl_tr(SL_T_EXIT), SL_CONFIRM_EXIT, 0);
            break;
        case SL_ERROR:
            strcpy(l->title, m->cancel_only_error && !m->network_test.control_error
                                 ? sl_tr(SL_T_TEST_FAILED)
                             : m->ending_game ? sl_tr(SL_T_END_GAME_CONFIRM)
                             : m->had_stream  ? sl_tr(SL_T_STREAM_INTERRUPTED)
                                              : sl_tr(SL_T_CONNECT_FAILED));
            text(l, 320, 232, 30, m->error);
            text(l, 320, 286, 20, sl_tr(SL_T_ERROR_DETAILS));
            text(l, 320, 316, 16, m->error_detail);
            text(l, 320, 352, 18, sl_tr(SL_T_LAST_ERROR_SAVED));
            if (m->cancel_only_error)
                row(l, 1, sl_tr(SL_T_TEST_CLOSE), SL_BACK, 0);
            else if ((m->intent.host.id || m->intent.type == SL_CMD_REMOTE_PAIR) && !m->ending_game)
                row(l, 2, sl_tr(SL_T_RETRY), SL_RETRY, 0);
            break;
        default:
            break;
        }
        if (m->page != SL_STOPPING && m->page != SL_INSTALLING && m->page != SL_UPDATING &&
            m->page != SL_CLOSING && m->page != SL_NETWORK_RESULT)
            button(l, 9, 320, 596, 640, 64,
                   m->page == SL_CONNECTING || m->page == SL_PAIRING || m->page == SL_SAVING
                       ? sl_tr(SL_T_CANCEL_KEY)
                       : sl_tr(SL_T_BACK_KEY),
                   SL_BACK, 0, false);
    }
    if (l->dialog) {
        l->drawer = m->page == SL_MENU;
        l->compact = m->page == SL_END_GAME || m->page == SL_DISCONNECT || m->page == SL_FORGET ||
                     m->page == SL_EXIT || m->page == SL_ERROR || m->page == SL_STOPPING ||
                     m->page == SL_INSTALLING || m->page == SL_UPDATING;
        l->panel_x = 272;
        l->panel_y = 96;
        l->panel_w = 736;
        l->panel_h = 588;
        if (l->drawer) {
            l->panel_x = 744;
            l->panel_y = 0;
            l->panel_w = 536;
            l->panel_h = 720;
            for (int i = 0; i < l->count; ++i) {
                sl_control *c = &l->controls[i];
                c->x = 776;
                c->w = 472;
                c->y = c->id == 9 ? 624 : 172 + (c->id - 100) * (m->page == SL_MENU ? 104 : 88);
                c->h = m->page == SL_MENU && c->id != 9 ? 88 : 72;
                if (m->page == SL_BANDWIDTH && c->id != 9) {
                    c->y = 156 + (c->id - 100) * 68;
                    c->h = 64;
                }
            }
            for (int i = 0; i < l->label_count; ++i)
                l->labels[i].x = 784;
        } else if (l->compact) {
            l->panel_x = 304;
            l->panel_y = 188;
            l->panel_w = 672;
            l->panel_h = 344;
            for (int i = 0; i < l->label_count; ++i) {
                l->labels[i].x = 344;
                l->labels[i].y = 292;
            }
            for (int i = 0; i < l->count; ++i) {
                sl_control *c = &l->controls[i];
                c->x = c->id == 9 ? 344 : 648;
                c->y = 420;
                c->w = 288;
                c->h = 72;
                if (c->id == 9)
                    strcpy(c->label, sl_tr(SL_T_CANCEL_KEY));
                else {
                    char title[160];
                    snprintf(title, sizeof(title), "A  %.150s", c->label);
                    snprintf(c->label, sizeof(c->label), "%s", title);
                    c->primary = true;
                }
            }
            if (m->page == SL_ERROR) {
                l->panel_h = 392;
                if (l->label_count > 0)
                    l->labels[0].y = 284;
                if (l->label_count > 1)
                    l->labels[1].y = 322;
                if (l->label_count > 2)
                    l->labels[2].y = 350;
                if (l->label_count > 3)
                    l->labels[3].y = 382;
                for (int i = 0; i < l->count; ++i)
                    l->controls[i].y = 468;
            }
            if (m->page == SL_STOPPING || m->page == SL_INSTALLING || m->page == SL_UPDATING) {
                l->panel_x = 360;
                l->panel_y = 256;
                l->panel_w = 560;
                l->panel_h = 208;
                if (m->page == SL_STOPPING && m->ending_game) {
                    l->panel_y = 208;
                    l->panel_h = 304;
                    sl_control *c = &l->controls[0];
                    c->x = l->panel_x + (l->panel_w - c->w) / 2;
                    c->y = l->panel_y + 192;
                    strcpy(c->label, sl_tr(SL_T_STOP_WAITING_KEY));
                }
            }
            if (m->page == SL_EXIT) {
                l->panel_y = 230;
                l->panel_h = 260;
                for (int i = 0; i < l->count; ++i)
                    l->controls[i].y = 378;
            }
        } else if (m->page == SL_SHORTCUT) {
            l->panel_y = 164;
            l->panel_h = 392;
            for (int i = 0; i < l->count; ++i) {
                sl_control *c = &l->controls[i];
                c->x = c->id == 9 ? 320 : 652;
                c->y = 444;
                c->w = 308;
                c->h = 72;
                c->primary = c->id != 9;
                if (c->primary)
                    snprintf(c->label, sizeof(c->label), "A  %s", sl_tr(SL_T_SHORTCUT_INSTALL));
                else
                    snprintf(c->label, sizeof(c->label), "%s", sl_tr(SL_T_CANCEL_KEY));
            }
        } else if (m->page == SL_UPDATE || m->page == SL_UPDATE_RESULT) {
            /* Like the shortcut question: B on the left, the A action on the
             * right, or B centred when there is nothing to confirm. */
            l->panel_y = 164;
            l->panel_h = m->page == SL_UPDATE ? 440 : 392;
            for (int i = 0; i < l->count; ++i) {
                sl_control *c = &l->controls[i];
                if (c->kind == SL_CONTROL_CHECKBOX) {
                    c->x = l->panel_x + 40;
                    c->w = l->panel_w - 80;
                    continue;
                }
                c->x = l->count == 1 ? l->panel_x + (l->panel_w - 308) / 2 : c->id == 9 ? 320 : 652;
                c->y = m->page == SL_UPDATE ? 492 : 444;
                c->w = 308;
                c->h = 72;
                c->primary = c->id != 9;
                char label[160];
                snprintf(label, sizeof(label), "%s%.150s", c->primary ? "A  " : "", c->label);
                if (!c->primary)
                    snprintf(label, sizeof(label), "%s",
                             m->page == SL_UPDATE ? sl_tr(SL_T_CANCEL_KEY) : sl_tr(SL_T_BACK_KEY));
                snprintf(c->label, sizeof(c->label), "%s", label);
            }
        } else if (m->page == SL_INSTALL_RESULT) {
            l->panel_y = 164;
            l->panel_h = 420;
            l->labels[0].y = 272;
            l->labels[1].y = 376;
            l->controls[0].y = 472;
        } else if (m->page == SL_PAIRING) {
            l->panel_y = 160;
            l->panel_h = 420;
            l->controls[l->count - 1].y = 484;
            l->labels[0].y = 260;
        }
        if (!l->drawer && !l->compact) {
            for (int i = 0; i < l->label_count; ++i)
                if (!l->labels[i].center)
                    l->labels[i].x = l->panel_x + 40;
            for (int i = 0; i < l->count; ++i)
                if (l->controls[i].id == 9) {
                    l->controls[i].x = l->panel_x + 40;
                    l->controls[i].w = m->page == SL_NETWORK_RESULT ? l->panel_w - 80 : 180;
                }
        }
        if (settings_page(m)) {
            /* Full-screen custom settings surface (rendered by ui_renderer). */
            l->panel_x = 0;
            l->panel_y = 0;
            l->panel_w = 1280;
            l->panel_h = 720;
            int index = 0;
            for (int i = 0; i < l->count; ++i) {
                sl_control *c = &l->controls[i];
                if (c->id == 9) {
                    c->x = 1032;
                    c->y = 48;
                    c->w = 200;
                    c->h = 56;
                    continue;
                }
                if (m->page == SL_SETTINGS) {
                    int col = index % 2, row_i = index / 2;
                    c->x = 48 + col * 604;
                    c->y = 184 + row_i * 234;
                    c->w = 580;
                    c->h = 210;
                } else if (m->page == SL_BANDWIDTH) {
                    int col = index % 2, row_i = index / 2;
                    c->x = 48 + col * 604;
                    c->y = 174 + row_i * 96;
                    c->w = 580;
                    c->h = 84;
                } else if (m->page == SL_STREAM_SETTINGS) {
                    int col = index % 2, row_i = index / 2;
                    c->x = 48 + col * 604;
                    c->y = 174 + row_i * 120;
                    c->w = 580;
                    c->h = 100;
                } else if (m->page == SL_HOST_SETTINGS) {
                    c->x = 48;
                    c->y = 168 + index * 88;
                    c->w = 1184;
                    c->h = 78;
                } else if (settings_choice(m)) {
                    c->x = 48;
                    c->y = 184 + index * 84;
                    c->w = 1184;
                    c->h = 72;
                } else {
                    c->x = 48;
                    c->y = 184 + index * 112;
                    c->w = 1184;
                    c->h = 96;
                }
                ++index;
            }
        }
        l->opacity = sl_ui_overlay_opacity(m);
        l->offset_x = l->drawer ? (int)(536 * (1.f - l->opacity)) : 0;
        l->offset_y = l->drawer ? 0 : (int)(20 * (1.f - l->opacity));
    } else
        l->opacity = 1.f;
    if (m->page == SL_HOME) {
        if (adding) {
            bool valid = false;
            for (int i = 0; i < l->count; ++i)
                if (l->controls[i].id == m->focus && !l->controls[i].disabled)
                    valid = true;
            if (!valid) {
                m->focus = 0;
                for (int i = 0; i < l->count; ++i)
                    if (l->controls[i].action == SL_CONNECT_HOST && !l->controls[i].disabled) {
                        m->focus = l->controls[i].id;
                        break;
                    }
                if (!m->focus)
                    m->focus = m->cloud_ready && m->add_focus == 30 ? 30 : 31;
            }
            m->add_focus = m->focus;
        } else {
            bool valid = false;
            for (int i = 0; i < l->count; ++i)
                if (l->controls[i].id == m->focus && !l->controls[i].disabled)
                    valid = true;
            if (!valid)
                m->focus = 30;
        }
        if (h)
            h->focus = m->focus;
        m->games_host = h ? h->id : 0;
        m->games_scroll = m->games_target = 0.f;
        m->games_dragging = false;
        return;
    }
    if (m->page == SL_CONNECTING || m->page == SL_NETWORK_TEST || m->page == SL_SAVING ||
        m->page == SL_PAIRING) {
        m->focus = 0; /* B/touch shortcut, never an A-selectable cancellation. */
        return;
    }
    bool found = false;
    for (int i = 0; i < l->count; ++i)
        if (l->controls[i].id == m->focus && !l->controls[i].disabled)
            found = true;
    if (!found) {
        m->focus = 0;
        for (int i = 0; i < l->count; ++i)
            if (!l->controls[i].disabled) {
                m->focus = l->controls[i].id;
                break;
            }
    }
    if (l->compact || m->page == SL_SHORTCUT) {
        m->focus = 0;
        for (int i = 0; i < l->count; ++i)
            if (l->controls[i].primary)
                m->focus = l->controls[i].id;
    }
}
