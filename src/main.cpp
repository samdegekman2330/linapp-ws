// LinApp-WS — native GTK4/libadwaita WhatsApp client GUI.
// Talks to the Go core helper ("wacore") over JSON lines: commands to
// core stdin, events from core stdout. Call media via GStreamer with
// graceful degradation when plugins/devices are missing.

#include <adwaita.h>
#include <json-glib/json-glib.h>
#include <gst/gst.h>
#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>

#include <algorithm>
#include <ctime>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

struct Chat {
    std::string jid, name, preview, avatar;
    gint64 ts = 0;
    int unread = 0;
    bool pinned = false, archived = false, muted = false;
    bool group = false, bot = false;
};

struct Message {
    std::string id, senderName, text, kind, media;
    gint64 ts = 0;
    bool fromMe = false;
};

struct Settings {
    std::string language = "en";
    std::string mic, speaker, camera;
};

struct App {
    GtkApplication *gtkApp = nullptr;
    GtkWidget *window = nullptr;
    GtkWidget *toastOverlay = nullptr;
    GtkWidget *mainStack = nullptr;
    GtkWidget *searchEntry = nullptr;
    GtkWidget *chatList = nullptr;
    GtkWidget *statusLabel = nullptr;
    GtkWidget *refreshBtn = nullptr;
    GtkWidget *menuBtn = nullptr;
    GtkWidget *chatAvatarBox = nullptr;
    GtkWidget *chatNameLabel = nullptr;
    GtkWidget *chatStatusLabel = nullptr;
    GtkWidget *audioCallBtn = nullptr;
    GtkWidget *videoCallBtn = nullptr;
    GtkWidget *chatMenuBtn = nullptr;
    GtkWidget *typingRevealer = nullptr;
    GtkWidget *typingLabel = nullptr;
    GtkWidget *msgScroll = nullptr;
    GtkWidget *msgBox = nullptr;
    GtkWidget *composerEntry = nullptr;
    GtkWidget *attachBtn = nullptr;
    GtkWidget *emojiBtn = nullptr;
    GtkWidget *sendBtn = nullptr;
    GtkWidget *qrPicture = nullptr;
    GtkWidget *qrTitle = nullptr;
    GtkWidget *qrText = nullptr;
    GtkWidget *qrStatus = nullptr;
    GtkWidget *errorTitle = nullptr;
    GtkWidget *errorText = nullptr;
    GtkWidget *errorRetryBtn = nullptr;

    Settings settings;
    std::vector<Chat> chats;
    std::map<std::string, std::vector<Message>> messagesByJid;
    std::string currentJid;
    std::string connState = "connecting";
    std::string connText;
    bool suppressSelection = false;
    bool mockMode = false;

    GSubprocess *core = nullptr;
    GOutputStream *coreStdin = nullptr;
    GDataInputStream *coreStdout = nullptr;
    GMutex coreMutex;

    GtkWidget *callWindow = nullptr;
    GtkWidget *callAvatarBox = nullptr;
    GtkWidget *callNameLabel = nullptr;
    GtkWidget *callStateLabel = nullptr;
    GtkWidget *callRemoteBox = nullptr;
    GtkWidget *callLocalBox = nullptr;
    GtkWidget *callRemoteLabel = nullptr;
    GtkWidget *callLocalLabel = nullptr;
    GtkWidget *callAnswerBtn = nullptr;
    GtkWidget *callRejectBtn = nullptr;
    GtkWidget *callMuteBtn = nullptr;
    GtkWidget *callCameraBtn = nullptr;
    GtkWidget *callHangupBtn = nullptr;
    std::string callJid, callName, callState;
    bool callVideo = false, callMuted = false, callPeerMuted = false;
    bool suppressCallToggles = false;

    GstElement *micPipe = nullptr;
    GstElement *speakerPipe = nullptr;
    GstElement *cameraPipe = nullptr;
    GstElement *remoteVideoPipe = nullptr;
};

static App *g_app = nullptr;

// key -> {english, nederlands}
static const std::map<std::string, std::pair<const char *, const char *>> &strings() {
    static const std::map<std::string, std::pair<const char *, const char *>> s = {
        {"search_chats", {"Search chats…", "Zoek chats…"}},
        {"select_chat", {"Select a chat to start messaging", "Selecteer een chat om te beginnen"}},
        {"type_message", {"Type a message…", "Typ een bericht…"}},
        {"send", {"Send", "Verstuur"}},
        {"attach", {"Attach file", "Bestand bijvoegen"}},
        {"emoji", {"Emoji", "Emoji"}},
        {"refresh", {"Refresh", "Vernieuwen"}},
        {"resync", {"Resync chats", "Chats opnieuw synchroniseren"}},
        {"settings", {"Settings", "Instellingen"}},
        {"about", {"About LinApp-WS", "Over LinApp-WS"}},
        {"quit", {"Quit", "Afsluiten"}},
        {"audio_call", {"Voice call", "Spraakgesprek"}},
        {"video_call", {"Video call", "Videogesprek"}},
        {"chat_options", {"Chat options", "Chatopties"}},
        {"pin", {"Pin chat", "Chat vastzetten"}},
        {"unpin", {"Unpin chat", "Chat losmaken"}},
        {"archive", {"Archive chat", "Chat archiveren"}},
        {"unarchive", {"Unarchive chat", "Chat dearchiveren"}},
        {"mute_chat", {"Mute notifications", "Meldingen dempen"}},
        {"unmute_chat", {"Unmute notifications", "Meldingen inschakelen"}},
        {"mark_read", {"Mark as read", "Markeer als gelezen"}},
        {"archived", {"Archived", "Gearchiveerd"}},
        {"typing", {"typing…", "aan het typen…"}},
        {"online", {"online", "online"}},
        {"group", {"Group", "Groep"}},
        {"bot", {"Bot", "Bot"}},
        {"you", {"You", "Jij"}},
        {"unknown", {"Unknown", "Onbekend"}},
        {"qr_title", {"Link LinApp-WS", "Koppel LinApp-WS"}},
        {"qr_instructions",
         {"Open WhatsApp on your phone, go to Settings → Linked devices → "
          "Link a device, and scan this QR code.",
          "Open WhatsApp op je telefoon, ga naar Instellingen → Gekoppelde "
          "apparaten → Apparaat koppelen en scan deze QR-code."}},
        {"qr_waiting", {"Waiting for QR code from core…", "Wachten op QR-code van de core…"}},
        {"connecting", {"Connecting…", "Verbinden…"}},
        {"connected", {"Connected", "Verbonden"}},
        {"disconnected", {"Disconnected", "Verbinding verbroken"}},
        {"logged_out", {"Logged out", "Uitgelogd"}},
        {"wasa_ready", {"Ready", "Klaar"}},
        {"core_missing_title", {"Core helper not found", "Core-helper niet gevonden"}},
        {"core_missing_text",
         {"LinApp-WS needs the Go core helper (wacore) next to the executable, "
          "in ./core/wacore, or pointed to by the LINAPP_CORE environment variable.\n\n"
          "Build it with:\n  cd core && go build -o wacore .\n\n"
          "Then restart LinApp-WS, or set LINAPP_CORE=/path/to/wacore.",
          "LinApp-WS heeft de Go-core-helper (wacore) nodig naast het programma, "
          "in ./core/wacore, of aangewezen via de omgevingsvariabele LINAPP_CORE.\n\n"
          "Bouw hem met:\n  cd core && go build -o wacore .\n\n"
          "Start LinApp-WS daarna opnieuw, of zet LINAPP_CORE=/pad/naar/wacore."}},
        {"retry", {"Retry", "Opnieuw proberen"}},
        {"language", {"Language", "Taal"}},
        {"microphone", {"Microphone", "Microfoon"}},
        {"speaker", {"Speaker", "Luidspreker"}},
        {"camera", {"Camera", "Camera"}},
        {"default_device", {"Default", "Standaard"}},
        {"mock_note", {"Mock mode is on (LINAPP_MOCK=1): no real WhatsApp connection.",
                       "Mock-modus staat aan (LINAPP_MOCK=1): geen echte WhatsApp-verbinding."}},
        {"mock_off_note", {"Mock mode is off. Set LINAPP_MOCK=1 to run the core in mock mode.",
                           "Mock-modus staat uit. Zet LINAPP_MOCK=1 om de core in mock-modus te draaien."}},
        {"close", {"Close", "Sluiten"}},
        {"calling", {"Calling…", "Bellen…"}},
        {"incoming_call", {"Incoming call", "Inkomend gesprek"}},
        {"incoming_video", {"Incoming video call", "Inkomend videogesprek"}},
        {"call_connecting", {"Connecting call…", "Gesprek verbinden…"}},
        {"call_active", {"In call", "In gesprek"}},
        {"call_ended", {"Call ended", "Gesprek beëindigd"}},
        {"call_error", {"Call error", "Gespreksfout"}},
        {"answer", {"Answer", "Opnemen"}},
        {"reject", {"Reject", "Weigeren"}},
        {"hangup", {"Hang up", "Ophangen"}},
        {"mute_mic", {"Mute microphone", "Microfoon dempen"}},
        {"camera_toggle", {"Camera on/off", "Camera aan/uit"}},
        {"peer_muted", {"Peer is muted", "De ander is gedempt"}},
        {"you_muted", {"You are muted", "Je bent gedempt"}},
        {"remote_video", {"Remote video", "Video van de ander"}},
        {"local_video", {"Your camera", "Jouw camera"}},
        {"no_camera", {"No camera available", "Geen camera beschikbaar"}},
        {"no_mic", {"No microphone available", "Geen microfoon beschikbaar"}},
        {"no_speaker", {"No speaker available", "Geen luidspreker beschikbaar"}},
        {"image", {"Image", "Afbeelding"}},
        {"attachment", {"Attachment", "Bijlage"}},
        {"about_text",
         {"A native GTK4/libadwaita WhatsApp client for Linux.\nNo Electron, just native calls and chats.",
          "Een native GTK4/libadwaita WhatsApp-client voor Linux.\nGeen Electron, gewoon native gesprekken en chats."}},
        {"version", {"Version", "Versie"}},
        {"today", {"Today", "Vandaag"}},
        {"yesterday", {"Yesterday", "Gisteren"}},
    };
    return s;
}

static std::string tr(const std::string &key) {
    auto it = strings().find(key);
    if (it == strings().end()) return key;
    return (g_app && g_app->settings.language == "nl") ? it->second.second
                                                       : it->second.first;
}

static std::string settings_path() {
    return std::string(g_get_user_config_dir()) + "/linapp-ws/settings.ini";
}

static void settings_load() {
    GKeyFile *kf = g_key_file_new();
    if (g_key_file_load_from_file(kf, settings_path().c_str(), G_KEY_FILE_NONE, nullptr)) {
        gchar *v;
        if ((v = g_key_file_get_string(kf, "general", "language", nullptr))) {
            g_app->settings.language = v; g_free(v);
        }
        if ((v = g_key_file_get_string(kf, "devices", "microphone", nullptr))) {
            g_app->settings.mic = v; g_free(v);
        }
        if ((v = g_key_file_get_string(kf, "devices", "speaker", nullptr))) {
            g_app->settings.speaker = v; g_free(v);
        }
        if ((v = g_key_file_get_string(kf, "devices", "camera", nullptr))) {
            g_app->settings.camera = v; g_free(v);
        }
    }
    g_key_file_unref(kf);
    if (g_app->settings.language != "nl") g_app->settings.language = "en";
}

static void settings_save() {
    GKeyFile *kf = g_key_file_new();
    g_key_file_set_string(kf, "general", "language", g_app->settings.language.c_str());
    g_key_file_set_string(kf, "devices", "microphone", g_app->settings.mic.c_str());
    g_key_file_set_string(kf, "devices", "speaker", g_app->settings.speaker.c_str());
    g_key_file_set_string(kf, "devices", "camera", g_app->settings.camera.c_str());
    std::string dir = std::string(g_get_user_config_dir()) + "/linapp-ws";
    g_mkdir_with_parents(dir.c_str(), 0755);
    g_key_file_save_to_file(kf, settings_path().c_str(), nullptr);
    g_key_file_unref(kf);
}

static std::string json_escape(const std::string &in) {
    std::string out;
    for (unsigned char c : in) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8]; g_snprintf(buf, sizeof buf, "\\u%04x", c); out += buf;
                } else out += (char)c;
        }
    }
    return out;
}

static void core_send(const std::string &jsonLine) {
    if (!g_app->coreStdin) return;
    std::string line = jsonLine + "\n";
    g_mutex_lock(&g_app->coreMutex);
    g_output_stream_write_all(g_app->coreStdin, line.data(), line.size(),
                              nullptr, nullptr, nullptr);
    g_output_stream_flush(g_app->coreStdin, nullptr, nullptr);
    g_mutex_unlock(&g_app->coreMutex);
}

static void toast(const std::string &msg) {
    if (!g_app->toastOverlay || msg.empty()) return;
    adw_toast_overlay_add_toast(ADW_TOAST_OVERLAY(g_app->toastOverlay),
                                adw_toast_new(msg.c_str()));
}

static gint64 norm_ts(gint64 ts) {
    if (ts > 100000000000LL) ts /= 1000;
    return ts;
}

static std::string format_time(gint64 ts) {
    ts = norm_ts(ts);
    if (ts <= 0) return "";
    time_t t = (time_t)ts; struct tm tmv; localtime_r(&t, &tmv);
    time_t now = time(nullptr); struct tm nowv; localtime_r(&now, &nowv);
    char buf[64];
    if (tmv.tm_year == nowv.tm_year && tmv.tm_yday == nowv.tm_yday)
        strftime(buf, sizeof buf, "%H:%M", &tmv);
    else if (tmv.tm_year == nowv.tm_year)
        strftime(buf, sizeof buf, "%d %b", &tmv);
    else
        strftime(buf, sizeof buf, "%d/%m/%y", &tmv);
    return buf;
}

static std::string format_clock(gint64 ts) {
    ts = norm_ts(ts);
    if (ts <= 0) return "";
    time_t t = (time_t)ts; struct tm tmv; localtime_r(&t, &tmv);
    char buf[16]; strftime(buf, sizeof buf, "%H:%M", &tmv);
    return buf;
}

static std::string format_day(gint64 ts) {
    time_t t = (time_t)norm_ts(ts); struct tm tmv; localtime_r(&t, &tmv);
    time_t now = time(nullptr); struct tm nowv; localtime_r(&now, &nowv);
    if (tmv.tm_year == nowv.tm_year && tmv.tm_yday == nowv.tm_yday) return tr("today");
    time_t y = now - 86400; struct tm yv; localtime_r(&y, &yv);
    if (tmv.tm_year == yv.tm_year && tmv.tm_yday == yv.tm_yday) return tr("yesterday");
    char buf[64]; strftime(buf, sizeof buf, "%d %B %Y", &tmv);
    return buf;
}

static bool same_day(gint64 a, gint64 b) {
    time_t ta = (time_t)norm_ts(a), tb = (time_t)norm_ts(b);
    struct tm va, vb; localtime_r(&ta, &va); localtime_r(&tb, &vb);
    return va.tm_year == vb.tm_year && va.tm_yday == vb.tm_yday;
}

static std::string lower_str(const std::string &s) {
    gchar *l = g_utf8_strdown(s.c_str(), -1);
    std::string r = l ? l : s; g_free(l);
    return r;
}

static GdkTexture *texture_from_media(const std::string &media) {
    if (media.empty()) return nullptr;
    std::string data = media;
    if (data.rfind("data:", 0) == 0) {
        size_t comma = data.find(',');
        if (comma != std::string::npos) data = data.substr(comma + 1);
    }
    if (data.size() < 4096 && (data[0] == '/' || data.rfind("file://", 0) == 0)) {
        std::string path = data.rfind("file://", 0) == 0 ? data.substr(7) : data;
        GError *err = nullptr;
        GdkTexture *tex = gdk_texture_new_from_filename(path.c_str(), &err);
        if (err) g_error_free(err);
        return tex;
    }
    if (data.rfind("http://", 0) == 0 || data.rfind("https://", 0) == 0)
        return nullptr; // remote URLs are not fetched by the GUI
    gsize len = 0;
    guchar *raw = g_base64_decode(data.c_str(), &len);
    if (!raw || len == 0) { g_free(raw); return nullptr; }
    GBytes *bytes = g_bytes_new_take(raw, len);
    GError *err = nullptr;
    GdkTexture *tex = gdk_texture_new_from_bytes(bytes, &err);
    if (err) g_error_free(err);
    g_bytes_unref(bytes);
    return tex;
}

static GtkWidget *make_avatar(const std::string &name, const std::string &avatarB64, int size) {
    std::string display = name.empty() ? tr("unknown") : name;
    GtkWidget *av = adw_avatar_new(size, display.c_str(), TRUE);
    if (!avatarB64.empty()) {
        GdkTexture *tex = texture_from_media(avatarB64);
        if (tex) {
            adw_avatar_set_custom_image(ADW_AVATAR(av), GDK_PAINTABLE(tex));
            g_object_unref(tex);
        }
    }
    return av;
}

static const Chat *find_chat(const std::string &jid) {
    for (auto &c : g_app->chats) if (c.jid == jid) return &c;
    return nullptr;
}

// Real chat name if known; otherwise the number part of the JID.
// (Fixes the old mock bug that always showed "Onbekend".)
static std::string chat_display_name(const std::string &jid) {
    const Chat *c = find_chat(jid);
    if (c && !c->name.empty()) return c->name;
    std::string user = jid.substr(0, jid.find('@'));
    return user.empty() ? tr("unknown") : user;
}

static std::string jstr(JsonObject *o, const char *k) {
    if (!o || !json_object_has_member(o, k)) return "";
    JsonNode *n = json_object_get_member(o, k);
    if (!n || JSON_NODE_TYPE(n) != JSON_NODE_VALUE) return "";
    if (json_node_get_value_type(n) == G_TYPE_STRING) {
        const gchar *s = json_node_get_string(n);
        return s ? s : "";
    }
    if (json_node_get_value_type(n) == G_TYPE_INT64)
        return std::to_string(json_node_get_int(n));
    return "";
}
static gint64 jint(JsonObject *o, const char *k) {
    if (!o || !json_object_has_member(o, k)) return 0;
    JsonNode *n = json_object_get_member(o, k);
    if (!n || JSON_NODE_TYPE(n) != JSON_NODE_VALUE) return 0;
    if (json_node_get_value_type(n) == G_TYPE_INT64) return json_node_get_int(n);
    if (json_node_get_value_type(n) == G_TYPE_DOUBLE) return (gint64)json_node_get_double(n);
    if (json_node_get_value_type(n) == G_TYPE_STRING) {
        const gchar *s = json_node_get_string(n);
        return s ? g_ascii_strtoll(s, nullptr, 10) : 0;
    }
    return 0;
}
static bool jbool(JsonObject *o, const char *k) {
    if (!o || !json_object_has_member(o, k)) return false;
    JsonNode *n = json_object_get_member(o, k);
    if (!n || JSON_NODE_TYPE(n) != JSON_NODE_VALUE) return false;
    if (json_node_get_value_type(n) == G_TYPE_BOOLEAN) return json_node_get_boolean(n);
    if (json_node_get_value_type(n) == G_TYPE_INT64) return json_node_get_int(n) != 0;
    return false;
}
static std::string jmedia(JsonObject *o, const char *k) {
    if (!o || !json_object_has_member(o, k)) return "";
    JsonNode *n = json_object_get_member(o, k);
    if (!n) return "";
    if (JSON_NODE_TYPE(n) == JSON_NODE_OBJECT) {
        JsonObject *m = json_node_get_object(n);
        for (const char *f : {"data", "base64", "thumbnail", "path", "url"}) {
            std::string v = jstr(m, f);
            if (!v.empty()) return v;
        }
        return "";
    }
    return jstr(o, k);
}

// ---------------------------------------------------------- chat list

static void rebuild_chat_list();
static void render_messages();
static void update_chat_header();
static void apply_language();
static void show_call_window();
static void update_call_window();
static void media_start_for_call();
static void media_stop_all();
static void spawn_core();

static void clear_box(GtkWidget *box) {
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(box)) != nullptr)
        gtk_box_remove(GTK_BOX(box), child);
}

static void send_chat_action(const std::string &jid, const std::string &action, bool value) {
    core_send("{\"cmd\":\"chat_action\",\"jid\":\"" + json_escape(jid) +
              "\",\"action\":\"" + action + "\",\"value\":" + (value ? "true" : "false") + "}");
    // Optimistic local update; core will confirm with a fresh chats event.
    for (auto &c : g_app->chats) {
        if (c.jid != jid) continue;
        if (action == "pin") c.pinned = value;
        else if (action == "archive") c.archived = value;
        else if (action == "mute") c.muted = value;
        else if (action == "read" && value) c.unread = 0;
    }
    rebuild_chat_list();
    update_chat_header();
}

struct ActionData { std::string jid, action; bool value; };

static void on_chat_action_clicked(GtkButton *btn, gpointer user) {
    ActionData *d = static_cast<ActionData *>(user);
    GtkWidget *pop = gtk_widget_get_ancestor(GTK_WIDGET(btn), GTK_TYPE_POPOVER);
    if (pop) gtk_popover_popdown(GTK_POPOVER(pop));
    send_chat_action(d->jid, d->action, d->value);
}

static GtkWidget *make_chat_action_popover(const std::string &jid) {
    const Chat *c = find_chat(jid);
    GtkWidget *pop = gtk_popover_new();
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_margin_start(box, 6); gtk_widget_set_margin_end(box, 6);
    gtk_widget_set_margin_top(box, 6); gtk_widget_set_margin_bottom(box, 6);
    struct Item { const char *labelKey; const char *action; bool value; const char *icon; };
    std::vector<Item> items = {
        {c && c->pinned ? "unpin" : "pin", "pin", !(c && c->pinned), "view-pin-symbolic"},
        {c && c->archived ? "unarchive" : "archive", "archive", !(c && c->archived), "mail-archive-symbolic"},
        {c && c->muted ? "unmute_chat" : "mute_chat", "mute", !(c && c->muted), "audio-volume-muted-symbolic"},
        {"mark_read", "read", true, "mail-read-symbolic"},
    };
    for (auto &it : items) {
        GtkWidget *btn = gtk_button_new();
        gtk_widget_add_css_class(btn, "flat");
        GtkWidget *hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_box_append(GTK_BOX(hb), gtk_image_new_from_icon_name(it.icon));
        GtkWidget *lbl = gtk_label_new(tr(it.labelKey).c_str());
        gtk_label_set_xalign(GTK_LABEL(lbl), 0);
        gtk_box_append(GTK_BOX(hb), lbl);
        gtk_button_set_child(GTK_BUTTON(btn), hb);
        ActionData *d = new ActionData{jid, it.action, it.value};
        g_signal_connect_data(btn, "clicked", G_CALLBACK(on_chat_action_clicked), d,
                              [](gpointer p, GClosure *) { delete static_cast<ActionData *>(p); },
                              G_CONNECT_DEFAULT);
        gtk_box_append(GTK_BOX(box), btn);
    }
    gtk_popover_set_child(GTK_POPOVER(pop), box);
    return pop;
}

static void on_row_right_click(GtkGestureClick *gesture, int, double, double, gpointer user) {
    GtkWidget *row = GTK_WIDGET(user);
    const char *jid = static_cast<const char *>(g_object_get_data(G_OBJECT(row), "jid"));
    if (!jid) return;
    GtkWidget *pop = make_chat_action_popover(jid);
    gtk_widget_set_parent(pop, row);
    g_signal_connect(pop, "closed",
                     G_CALLBACK(+[](GtkPopover *p, gpointer) {
                         gtk_widget_unparent(GTK_WIDGET(p));
                     }), nullptr);
    gtk_popover_popup(GTK_POPOVER(pop));
    (void)gesture;
}

static GtkWidget *make_chat_row(const Chat &chat) {
    GtkWidget *row = gtk_list_box_row_new();
    g_object_set_data_full(G_OBJECT(row), "jid", g_strdup(chat.jid.c_str()), g_free);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_margin_start(box, 10); gtk_widget_set_margin_end(box, 10);
    gtk_widget_set_margin_top(box, 7); gtk_widget_set_margin_bottom(box, 7);
    gtk_box_append(GTK_BOX(box), make_avatar(chat_display_name(chat.jid), chat.avatar, 44));

    GtkWidget *texts = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    gtk_widget_set_hexpand(texts, TRUE);
    gtk_widget_set_valign(texts, GTK_ALIGN_CENTER);

    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    std::string name = chat_display_name(chat.jid);
    if (chat.bot) name += "  ·  " + tr("bot");
    GtkWidget *nameLbl = gtk_label_new(name.c_str());
    gtk_label_set_xalign(GTK_LABEL(nameLbl), 0);
    gtk_label_set_ellipsize(GTK_LABEL(nameLbl), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(nameLbl, TRUE);
    gtk_widget_add_css_class(nameLbl, "chat-name");
    gtk_box_append(GTK_BOX(top), nameLbl);
    if (chat.pinned)
        gtk_box_append(GTK_BOX(top), gtk_image_new_from_icon_name("view-pin-symbolic"));
    if (chat.muted)
        gtk_box_append(GTK_BOX(top), gtk_image_new_from_icon_name("audio-volume-muted-symbolic"));
    GtkWidget *timeLbl = gtk_label_new(format_time(chat.ts).c_str());
    gtk_widget_add_css_class(timeLbl, "dim-label");
    gtk_widget_add_css_class(timeLbl, "caption");
    if (chat.unread > 0) gtk_widget_add_css_class(timeLbl, "unread-time");
    gtk_box_append(GTK_BOX(top), timeLbl);
    gtk_box_append(GTK_BOX(texts), top);

    GtkWidget *bottom = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *prev = gtk_label_new(chat.preview.c_str());
    gtk_label_set_xalign(GTK_LABEL(prev), 0);
    gtk_label_set_ellipsize(GTK_LABEL(prev), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(prev), 34);
    gtk_widget_set_hexpand(prev, TRUE);
    gtk_widget_add_css_class(prev, "dim-label");
    gtk_box_append(GTK_BOX(bottom), prev);
    if (chat.unread > 0) {
        GtkWidget *badge = gtk_label_new(std::to_string(chat.unread).c_str());
        gtk_widget_add_css_class(badge, "unread-badge");
        gtk_widget_set_valign(badge, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(bottom), badge);
    }
    gtk_box_append(GTK_BOX(texts), bottom);
    gtk_box_append(GTK_BOX(box), texts);
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);

    GtkGesture *gesture = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(gesture), GDK_BUTTON_SECONDARY);
    g_signal_connect(gesture, "pressed", G_CALLBACK(on_row_right_click), row);
    gtk_widget_add_controller(row, GTK_EVENT_CONTROLLER(gesture));
    return row;
}

static void rebuild_chat_list() {
    if (!g_app->chatList) return;
    std::string filter = g_app->searchEntry
        ? lower_str(gtk_editable_get_text(GTK_EDITABLE(g_app->searchEntry))) : "";

    std::vector<const Chat *> sorted;
    for (auto &c : g_app->chats) sorted.push_back(&c);
    std::sort(sorted.begin(), sorted.end(), [](const Chat *a, const Chat *b) {
        if (a->archived != b->archived) return !a->archived;
        if (a->pinned != b->pinned) return a->pinned;
        return a->ts > b->ts;
    });

    g_app->suppressSelection = true;
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(g_app->chatList)) != nullptr)
        gtk_list_box_remove(GTK_LIST_BOX(g_app->chatList), child);

    bool archivedHeaderShown = false;
    GtkWidget *rowToSelect = nullptr;
    for (const Chat *c : sorted) {
        if (!filter.empty() &&
            lower_str(c->name).find(filter) == std::string::npos &&
            lower_str(c->preview).find(filter) == std::string::npos &&
            lower_str(c->jid).find(filter) == std::string::npos)
            continue;
        if (c->archived && !archivedHeaderShown) {
            archivedHeaderShown = true;
            GtkWidget *hdr = gtk_list_box_row_new();
            gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(hdr), FALSE);
            gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(hdr), FALSE);
            GtkWidget *lbl = gtk_label_new(tr("archived").c_str());
            gtk_label_set_xalign(GTK_LABEL(lbl), 0);
            gtk_widget_set_margin_start(lbl, 12);
            gtk_widget_set_margin_top(lbl, 10);
            gtk_widget_set_margin_bottom(lbl, 4);
            gtk_widget_add_css_class(lbl, "dim-label");
            gtk_widget_add_css_class(lbl, "caption-heading");
            gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(hdr), lbl);
            gtk_list_box_append(GTK_LIST_BOX(g_app->chatList), hdr);
        }
        GtkWidget *row = make_chat_row(*c);
        gtk_list_box_append(GTK_LIST_BOX(g_app->chatList), row);
        if (c->jid == g_app->currentJid) rowToSelect = row;
    }
    if (rowToSelect)
        gtk_list_box_select_row(GTK_LIST_BOX(g_app->chatList), GTK_LIST_BOX_ROW(rowToSelect));
    g_app->suppressSelection = false;
}

static void select_chat(const std::string &jid, bool notifyCore) {
    g_app->currentJid = jid;
    for (auto &c : g_app->chats)
        if (c.jid == jid) c.unread = 0;
    update_chat_header();
    render_messages();
    gtk_revealer_set_reveal_child(GTK_REVEALER(g_app->typingRevealer), FALSE);
    if (notifyCore)
        core_send("{\"cmd\":\"open_chat\",\"jid\":\"" + json_escape(jid) + "\"}");
}

static void on_row_selected(GtkListBox *, GtkListBoxRow *row, gpointer) {
    if (!row || g_app->suppressSelection) return;
    const char *jid = static_cast<const char *>(g_object_get_data(G_OBJECT(row), "jid"));
    if (!jid) return;
    select_chat(jid, true);
    rebuild_chat_list(); // refresh unread badge of the opened chat
}

// --------------------------------------------------------- conversation

static const char *sender_color(const std::string &name) {
    static const char *palette[] = {"#e91e63", "#9c27b0", "#3f51b5", "#009688",
                                    "#ff5722", "#795548", "#607d8b", "#c2185b",
                                    "#00796b", "#f57c00", "#5e35b1", "#00838f"};
    guint h = g_str_hash(name.c_str());
    return palette[h % G_N_ELEMENTS(palette)];
}

static void show_image_dialog(GdkTexture *tex) {
    GtkWidget *win = gtk_window_new();
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(g_app->window));
    gtk_window_set_modal(GTK_WINDOW(win), TRUE);
    gtk_window_set_title(GTK_WINDOW(win), tr("image").c_str());
    gtk_window_set_default_size(GTK_WINDOW(win), 720, 560);
    GtkWidget *pic = gtk_picture_new_for_paintable(GDK_PAINTABLE(tex));
    gtk_picture_set_content_fit(GTK_PICTURE(pic), GTK_CONTENT_FIT_CONTAIN);
    gtk_picture_set_can_shrink(GTK_PICTURE(pic), TRUE);
    gtk_window_set_child(GTK_WINDOW(win), pic);
    gtk_window_present(GTK_WINDOW(win));
}

static void on_image_clicked(GtkGestureClick *, int, double, double, gpointer user) {
    show_image_dialog(GDK_TEXTURE(user));
}

static GtkWidget *make_bubble(const Message &m, bool isGroup) {
    GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_margin_start(outer, 14);
    gtk_widget_set_margin_end(outer, 14);
    gtk_widget_set_margin_top(outer, 2);
    gtk_widget_set_margin_bottom(outer, 2);
    gtk_widget_set_halign(outer, m.fromMe ? GTK_ALIGN_END : GTK_ALIGN_START);

    GtkWidget *bubble = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_add_css_class(bubble, "bubble");
    gtk_widget_add_css_class(bubble, m.fromMe ? "bubble-own" : "bubble-other");
    gtk_widget_set_size_request(bubble, -1, -1);

    if (!m.fromMe && isGroup && !m.senderName.empty()) {
        GtkWidget *sender = gtk_label_new(nullptr);
        gchar *esc = g_markup_escape_text(m.senderName.c_str(), -1);
        gchar *markup = g_strdup_printf(
            "<span foreground=\"%s\" weight=\"bold\" size=\"small\">%s</span>",
            sender_color(m.senderName), esc);
        gtk_label_set_markup(GTK_LABEL(sender), markup);
        g_free(esc); g_free(markup);
        gtk_label_set_xalign(GTK_LABEL(sender), 0);
        gtk_box_append(GTK_BOX(bubble), sender);
    }

    if (!m.media.empty() || m.kind == "image") {
        GdkTexture *tex = texture_from_media(m.media);
        if (tex) {
            GtkWidget *pic = gtk_picture_new_for_paintable(GDK_PAINTABLE(tex));
            gtk_picture_set_content_fit(GTK_PICTURE(pic), GTK_CONTENT_FIT_CONTAIN);
            gtk_picture_set_can_shrink(GTK_PICTURE(pic), TRUE);
            int w = gdk_texture_get_width(tex), h = gdk_texture_get_height(tex);
            double scale = std::min(1.0, 320.0 / std::max(1, w));
            gtk_widget_set_size_request(pic, (int)(w * scale), (int)(h * scale));
            gtk_widget_add_css_class(pic, "bubble-image");
            GtkGesture *click = gtk_gesture_click_new();
            g_signal_connect_data(click, "pressed", G_CALLBACK(on_image_clicked), tex,
                                  [](gpointer p, GClosure *) { g_object_unref(p); },
                                  G_CONNECT_DEFAULT);
            gtk_widget_add_controller(pic, GTK_EVENT_CONTROLLER(click));
            gtk_box_append(GTK_BOX(bubble), pic);
        } else if (m.kind == "image" || m.kind == "video" || m.kind == "document" ||
                   m.kind == "audio" || m.kind == "sticker") {
            GtkWidget *lbl = gtk_label_new(
                (std::string("📎 ") + (m.kind == "image" ? tr("image") : tr("attachment"))).c_str());
            gtk_label_set_xalign(GTK_LABEL(lbl), 0);
            gtk_box_append(GTK_BOX(bubble), lbl);
        }
    }

    if (!m.text.empty()) {
        GtkWidget *lbl = gtk_label_new(m.text.c_str());
        gtk_label_set_wrap(GTK_LABEL(lbl), TRUE);
        gtk_label_set_wrap_mode(GTK_LABEL(lbl), PANGO_WRAP_WORD_CHAR);
        gtk_label_set_max_width_chars(GTK_LABEL(lbl), 52);
        gtk_label_set_xalign(GTK_LABEL(lbl), 0);
        gtk_label_set_selectable(GTK_LABEL(lbl), TRUE);
        gtk_box_append(GTK_BOX(bubble), lbl);
    }

    GtkWidget *timeLbl = gtk_label_new(format_clock(m.ts).c_str());
    gtk_label_set_xalign(GTK_LABEL(timeLbl), 1);
    gtk_widget_add_css_class(timeLbl, "dim-label");
    gtk_widget_add_css_class(timeLbl, "caption");
    gtk_box_append(GTK_BOX(bubble), timeLbl);

    gtk_box_append(GTK_BOX(outer), bubble);
    return outer;
}

static gboolean scroll_messages_to_bottom(gpointer) {
    if (g_app->msgScroll) {
        GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(
            GTK_SCROLLED_WINDOW(g_app->msgScroll));
        gtk_adjustment_set_value(adj, gtk_adjustment_get_upper(adj));
    }
    return G_SOURCE_REMOVE;
}

static void render_messages() {
    if (!g_app->msgBox) return;
    clear_box(g_app->msgBox);
    if (g_app->currentJid.empty()) {
        GtkWidget *lbl = gtk_label_new(tr("select_chat").c_str());
        gtk_widget_add_css_class(lbl, "dim-label");
        gtk_widget_set_vexpand(lbl, TRUE);
        gtk_box_append(GTK_BOX(g_app->msgBox), lbl);
        return;
    }
    const Chat *chat = find_chat(g_app->currentJid);
    bool isGroup = chat && chat->group;
    auto it = g_app->messagesByJid.find(g_app->currentJid);
    if (it == g_app->messagesByJid.end() || it->second.empty()) {
        GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_set_vexpand(spacer, TRUE);
        gtk_box_append(GTK_BOX(g_app->msgBox), spacer);
        return;
    }
    gint64 lastTs = 0;
    for (auto &m : it->second) {
        if (m.ts > 0 && (lastTs == 0 || !same_day(lastTs, m.ts))) {
            GtkWidget *sep = gtk_label_new(format_day(m.ts).c_str());
            gtk_widget_add_css_class(sep, "date-separator");
            gtk_widget_set_halign(sep, GTK_ALIGN_CENTER);
            gtk_widget_set_margin_top(sep, 10);
            gtk_widget_set_margin_bottom(sep, 6);
            gtk_box_append(GTK_BOX(g_app->msgBox), sep);
        }
        if (m.ts > 0) lastTs = m.ts;
        gtk_box_append(GTK_BOX(g_app->msgBox), make_bubble(m, isGroup));
    }
    g_idle_add(scroll_messages_to_bottom, nullptr);
}

static void update_chat_header() {
    if (!g_app->chatNameLabel) return;
    bool hasChat = !g_app->currentJid.empty();
    clear_box(g_app->chatAvatarBox);
    if (hasChat) {
        const Chat *c = find_chat(g_app->currentJid);
        gtk_box_append(GTK_BOX(g_app->chatAvatarBox),
                       make_avatar(chat_display_name(g_app->currentJid),
                                   c ? c->avatar : "", 38));
        gtk_label_set_text(GTK_LABEL(g_app->chatNameLabel),
                           chat_display_name(g_app->currentJid).c_str());
        std::string sub;
        if (c && c->group) sub = tr("group");
        else if (c && c->bot) sub = tr("bot");
        else if (g_app->connState == "connected" || g_app->connState == "wasa-ready")
            sub = tr("online");
        else sub = tr(g_app->connState == "wasa-ready" ? "wasa_ready" : g_app->connState);
        gtk_label_set_text(GTK_LABEL(g_app->chatStatusLabel), sub.c_str());
        gtk_menu_button_set_popover(GTK_MENU_BUTTON(g_app->chatMenuBtn),
                                    make_chat_action_popover(g_app->currentJid));
    } else {
        gtk_label_set_text(GTK_LABEL(g_app->chatNameLabel), "LinApp-WS");
        gtk_label_set_text(GTK_LABEL(g_app->chatStatusLabel),
                           tr(g_app->connState == "wasa-ready" ? "wasa_ready"
                                                               : g_app->connState).c_str());
    }
    for (GtkWidget *w : {g_app->audioCallBtn, g_app->videoCallBtn, g_app->chatMenuBtn,
                         g_app->composerEntry, g_app->attachBtn, g_app->emojiBtn,
                         g_app->sendBtn})
        if (w) gtk_widget_set_sensitive(w, hasChat);
}

// -------------------------------------------------------------- composer

static void do_send_text() {
    if (g_app->currentJid.empty()) return;
    const char *text = gtk_editable_get_text(GTK_EDITABLE(g_app->composerEntry));
    if (!text || !*text) return;
    std::string msg = text;
    core_send("{\"cmd\":\"send\",\"jid\":\"" + json_escape(g_app->currentJid) +
              "\",\"text\":\"" + json_escape(msg) + "\"}");
    gtk_editable_set_text(GTK_EDITABLE(g_app->composerEntry), "");
    // Optimistic bubble; core may echo it back as a message event, in
    // which case the id-less duplicate is acceptable in mock flows but
    // we avoid it by only adding locally when disconnected from echo:
    // the core protocol sends "sent" + "message", so don't duplicate.
}

static void on_send_clicked(GtkButton *, gpointer) { do_send_text(); }
static void on_entry_activate(GtkEntry *, gpointer) { do_send_text(); }

static void on_attach_response(GtkFileDialog *dialog, GAsyncResult *res, gpointer) {
    GError *err = nullptr;
    GFile *file = gtk_file_dialog_open_finish(dialog, res, &err);
    if (err) { g_error_free(err); return; }
    if (!file) return;
    gchar *path = g_file_get_path(file);
    if (path && !g_app->currentJid.empty()) {
        const char *caption = gtk_editable_get_text(GTK_EDITABLE(g_app->composerEntry));
        core_send("{\"cmd\":\"send_attachment\",\"jid\":\"" +
                  json_escape(g_app->currentJid) + "\",\"path\":\"" +
                  json_escape(path) + "\",\"caption\":\"" +
                  json_escape(caption ? caption : "") + "\"}");
        gtk_editable_set_text(GTK_EDITABLE(g_app->composerEntry), "");
    }
    g_free(path);
    g_object_unref(file);
}

static void on_attach_clicked(GtkButton *, gpointer) {
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, tr("attach").c_str());
    gtk_file_dialog_open(dialog, GTK_WINDOW(g_app->window), nullptr,
                         GAsyncReadyCallback(on_attach_response), nullptr);
    g_object_unref(dialog);
}

static void on_emoji_clicked(GtkButton *btn, gpointer) {
    const char *emoji = static_cast<const char *>(g_object_get_data(G_OBJECT(btn), "emoji"));
    if (!emoji) return;
    GtkEditable *ed = GTK_EDITABLE(g_app->composerEntry);
    int pos = gtk_editable_get_position(ed);
    gtk_editable_insert_text(ed, emoji, -1, &pos);
    gtk_editable_set_position(ed, pos);
    GtkWidget *pop = gtk_widget_get_ancestor(GTK_WIDGET(btn), GTK_TYPE_POPOVER);
    if (pop) gtk_popover_popdown(GTK_POPOVER(pop));
    gtk_widget_grab_focus(g_app->composerEntry);
}

static GtkWidget *make_emoji_popover() {
    static const char *emojis[] = {
        "😀","😂","🥰","😍","😎","🤔","😅","🙏","👍","👎","👏","🔥",
        "❤️","💯","🎉","😴","🤣","😊","😭","😡","🥳","😏","🙄","💀",
        "👀","✨","⭐","🍺","☕","🚀","🐱","🐶","🌍","⚽","🎮","🎵",
    };
    GtkWidget *pop = gtk_popover_new();
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 2);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 2);
    int i = 0;
    for (const char *e : emojis) {
        GtkWidget *btn = gtk_button_new_with_label(e);
        gtk_widget_add_css_class(btn, "flat");
        g_object_set_data(G_OBJECT(btn), "emoji", (gpointer)e);
        g_signal_connect(btn, "clicked", G_CALLBACK(on_emoji_clicked), nullptr);
        gtk_grid_attach(GTK_GRID(grid), btn, i % 6, i / 6, 1, 1);
        i++;
    }
    gtk_popover_set_child(GTK_POPOVER(pop), grid);
    return pop;
}

// ------------------------------------------------------------ GStreamer

static bool gst_has_element(const char *name) {
    GstElementFactory *f = gst_element_factory_find(name);
    if (f) gst_object_unref(f);
    return f != nullptr;
}

// Try to build+start a pipeline; returns nullptr (and frees) on failure.
static GstElement *try_pipeline(const std::string &desc) {
    GError *err = nullptr;
    GstElement *pipe = gst_parse_launch(desc.c_str(), &err);
    if (err) { g_error_free(err); }
    if (!pipe) return nullptr;
    GstStateChangeReturn r = gst_element_set_state(pipe, GST_STATE_PLAYING);
    if (r == GST_STATE_CHANGE_FAILURE) {
        gst_element_set_state(pipe, GST_STATE_NULL);
        gst_object_unref(pipe);
        return nullptr;
    }
    // Give async state change a brief chance to fail (missing device etc.)
    GstState state = GST_STATE_VOID_PENDING;
    GstStateChangeReturn w = gst_element_get_state(pipe, &state, nullptr,
                                                   300 * GST_MSECOND);
    if (w == GST_STATE_CHANGE_FAILURE) {
        gst_element_set_state(pipe, GST_STATE_NULL);
        gst_object_unref(pipe);
        return nullptr;
    }
    return pipe;
}

static void stop_pipeline(GstElement **pipe) {
    if (*pipe) {
        gst_element_set_state(*pipe, GST_STATE_NULL);
        gst_object_unref(*pipe);
        *pipe = nullptr;
    }
}

static std::string gst_quote(const std::string &v) {
    std::string out = "\"";
    for (char c : v) { if (c == '"' || c == '\\') out += '\\'; out += c; }
    return out + "\"";
}

// Only pass device= when the stored choice looks like a device id/path
// (no spaces); display names from the monitor are kept in settings but
// the default device is used rather than failing the pipeline.
static std::string device_arg(const std::string &choice) {
    if (choice.empty() || choice.find(' ') != std::string::npos) return "";
    return " device=" + gst_quote(choice);
}

static gboolean send_audio_idle(gpointer data) {
    gchar *b64 = static_cast<gchar *>(data);
    core_send(std::string("{\"cmd\":\"audio_in\",\"data\":\"") + b64 + "\"}");
    g_free(b64);
    return G_SOURCE_REMOVE;
}
static gboolean send_video_idle(gpointer data) {
    gchar *b64 = static_cast<gchar *>(data);
    core_send(std::string("{\"cmd\":\"video_in\",\"data\":\"") + b64 + "\"}");
    g_free(b64);
    return G_SOURCE_REMOVE;
}

static GstFlowReturn on_mic_sample(GstAppSink *sink, gpointer) {
    GstSample *sample = gst_app_sink_pull_sample(sink);
    if (!sample) return GST_FLOW_OK;
    GstBuffer *buf = gst_sample_get_buffer(sample);
    GstMapInfo map;
    if (buf && gst_buffer_map(buf, &map, GST_MAP_READ)) {
        gchar *b64 = g_base64_encode(map.data, map.size);
        gst_buffer_unmap(buf, &map);
        g_idle_add(send_audio_idle, b64);
    }
    gst_sample_unref(sample);
    return GST_FLOW_OK;
}

static GstFlowReturn on_camera_sample(GstAppSink *sink, gpointer) {
    GstSample *sample = gst_app_sink_pull_sample(sink);
    if (!sample) return GST_FLOW_OK;
    GstBuffer *buf = gst_sample_get_buffer(sample);
    GstMapInfo map;
    if (buf && gst_buffer_map(buf, &map, GST_MAP_READ)) {
        gchar *b64 = g_base64_encode(map.data, map.size);
        gst_buffer_unmap(buf, &map);
        g_idle_add(send_video_idle, b64);
    }
    gst_sample_unref(sample);
    return GST_FLOW_OK;
}

static void set_video_box_paintable(GtkWidget *box, GtkWidget *fallbackLabel,
                                    GdkPaintable *paintable) {
    if (!box) return;
    clear_box(box);
    if (paintable) {
        GtkWidget *pic = gtk_picture_new_for_paintable(paintable);
        gtk_picture_set_content_fit(GTK_PICTURE(pic), GTK_CONTENT_FIT_CONTAIN);
        gtk_picture_set_can_shrink(GTK_PICTURE(pic), TRUE);
        gtk_widget_set_hexpand(pic, TRUE);
        gtk_widget_set_vexpand(pic, TRUE);
        gtk_box_append(GTK_BOX(box), pic);
    } else if (fallbackLabel) {
        gtk_box_append(GTK_BOX(box), fallbackLabel);
    }
}

// Attach gtk4paintablesink/gtksink output of `pipe` (element named
// `sinkName`) into a GtkBox. Returns false if no GTK video sink exists.
static bool attach_gtk_video_sink(GstElement *pipe, const char *sinkName,
                                  GtkWidget *box, GtkWidget *fallbackLabel) {
    GstElement *sink = gst_bin_get_by_name(GST_BIN(pipe), sinkName);
    if (!sink) return false;
    bool ok = false;
    if (g_object_class_find_property(G_OBJECT_GET_CLASS(sink), "paintable")) {
        GdkPaintable *paintable = nullptr;
        g_object_get(sink, "paintable", &paintable, nullptr);
        if (paintable) {
            set_video_box_paintable(box, fallbackLabel, paintable);
            g_object_unref(paintable);
            ok = true;
        }
    } else if (g_object_class_find_property(G_OBJECT_GET_CLASS(sink), "widget")) {
        GtkWidget *widget = nullptr;
        g_object_get(sink, "widget", &widget, nullptr);
        if (widget) {
            clear_box(box);
            gtk_widget_set_hexpand(widget, TRUE);
            gtk_widget_set_vexpand(widget, TRUE);
            gtk_box_append(GTK_BOX(box), widget);
            ok = true;
        }
    }
    gst_object_unref(sink);
    return ok;
}

static void media_start_mic() {
    if (g_app->micPipe) return;
    const char *sources[] = {"pulsesrc", "alsasrc", "autoaudiosrc"};
    for (const char *src : sources) {
        if (!gst_has_element(src)) continue;
        std::string dev = (std::string(src) == "autoaudiosrc")
                              ? "" : device_arg(g_app->settings.mic);
        std::string desc = std::string(src) + dev +
            " ! audioconvert ! audioresample"
            " ! audio/x-raw,format=S16LE,rate=16000,channels=1"
            " ! appsink name=sink emit-signals=true sync=false max-buffers=8 drop=true";
        g_app->micPipe = try_pipeline(desc);
        if (g_app->micPipe) break;
    }
    if (!g_app->micPipe) {
        toast(tr("no_mic"));
        return;
    }
    GstElement *sink = gst_bin_get_by_name(GST_BIN(g_app->micPipe), "sink");
    if (sink) {
        g_signal_connect(sink, "new-sample", G_CALLBACK(on_mic_sample), nullptr);
        gst_object_unref(sink);
    }
}

static void media_start_speaker() {
    if (g_app->speakerPipe) return;
    const char *sinks[] = {"pulsesink", "alsasink", "autoaudiosink"};
    for (const char *snk : sinks) {
        if (!gst_has_element(snk)) continue;
        std::string dev = (std::string(snk) == "autoaudiosink")
                              ? "" : device_arg(g_app->settings.speaker);
        std::string desc =
            "appsrc name=src is-live=true format=time do-timestamp=true"
            " caps=audio/x-raw,format=S16LE,rate=16000,channels=1,layout=interleaved"
            " ! audioconvert ! audioresample ! " +
            std::string(snk) + dev + " sync=false";
        g_app->speakerPipe = try_pipeline(desc);
        if (g_app->speakerPipe) break;
    }
    if (!g_app->speakerPipe) toast(tr("no_speaker"));
}

static void media_start_camera() {
    if (g_app->cameraPipe) return;
    if (!gst_has_element("v4l2src") || !gst_has_element("x264enc")) {
        if (g_app->callLocalLabel)
            gtk_label_set_text(GTK_LABEL(g_app->callLocalLabel), tr("no_camera").c_str());
        toast(tr("no_camera"));
        return;
    }
    std::string dev = device_arg(g_app->settings.camera);
    std::string base = "v4l2src" + dev +
        " ! videoconvert ! videoscale"
        " ! video/x-raw,width=640,height=360,framerate=30/1";
    std::string encode =
        "queue ! x264enc tune=zerolatency byte-stream=true key-int-max=30"
        " speed-preset=ultrafast"
        " ! video/x-h264,stream-format=byte-stream,alignment=au"
        " ! appsink name=sink emit-signals=true sync=false max-buffers=8 drop=true";
    // Preferred: tee to local preview via gtk4paintablesink.
    if (gst_has_element("gtk4paintablesink")) {
        g_app->cameraPipe = try_pipeline(
            base + " ! tee name=t t. ! " + encode +
            " t. ! queue ! videoconvert ! gtk4paintablesink name=localprev sync=false");
        if (g_app->cameraPipe)
            attach_gtk_video_sink(g_app->cameraPipe, "localprev",
                                  g_app->callLocalBox, g_app->callLocalLabel);
    }
    if (!g_app->cameraPipe)
        g_app->cameraPipe = try_pipeline(base + " ! " + encode);
    if (!g_app->cameraPipe) {
        if (g_app->callLocalLabel)
            gtk_label_set_text(GTK_LABEL(g_app->callLocalLabel), tr("no_camera").c_str());
        toast(tr("no_camera"));
        return;
    }
    GstElement *sink = gst_bin_get_by_name(GST_BIN(g_app->cameraPipe), "sink");
    if (sink) {
        g_signal_connect(sink, "new-sample", G_CALLBACK(on_camera_sample), nullptr);
        gst_object_unref(sink);
    }
}

static void media_start_remote_video() {
    if (g_app->remoteVideoPipe) return;
    if (!gst_has_element("avdec_h264")) {
        if (g_app->callRemoteLabel)
            gtk_label_set_text(GTK_LABEL(g_app->callRemoteLabel),
                               (tr("remote_video") + " — " + tr("no_camera")).c_str());
        return;
    }
    std::string head =
        "appsrc name=src is-live=true format=time do-timestamp=true"
        " caps=video/x-h264,stream-format=byte-stream,alignment=au"
        " ! h264parse ! avdec_h264 ! videoconvert";
    if (gst_has_element("gtk4paintablesink")) {
        g_app->remoteVideoPipe =
            try_pipeline(head + " ! gtk4paintablesink name=remoteprev sync=false");
        if (g_app->remoteVideoPipe &&
            attach_gtk_video_sink(g_app->remoteVideoPipe, "remoteprev",
                                  g_app->callRemoteBox, g_app->callRemoteLabel))
            return;
    }
    if (!g_app->remoteVideoPipe && gst_has_element("gtksink")) {
        g_app->remoteVideoPipe = try_pipeline(head + " ! gtksink name=remoteprev sync=false");
        if (g_app->remoteVideoPipe &&
            attach_gtk_video_sink(g_app->remoteVideoPipe, "remoteprev",
                                  g_app->callRemoteBox, g_app->callRemoteLabel))
            return;
    }
    if (!g_app->remoteVideoPipe) {
        // Still consume the stream so the core doesn't block; show label.
        g_app->remoteVideoPipe = try_pipeline(head + " ! fakesink sync=false");
        if (g_app->callRemoteLabel)
            gtk_label_set_text(GTK_LABEL(g_app->callRemoteLabel), tr("remote_video").c_str());
    }
}

static void media_start_for_call() {
    media_start_mic();
    media_start_speaker();
    if (g_app->callVideo) {
        media_start_camera();
        media_start_remote_video();
    }
}

static void media_stop_all() {
    stop_pipeline(&g_app->micPipe);
    stop_pipeline(&g_app->speakerPipe);
    stop_pipeline(&g_app->cameraPipe);
    stop_pipeline(&g_app->remoteVideoPipe);
    if (g_app->callRemoteBox && g_app->callRemoteLabel) {
        // Re-parent fallback labels for the next call.
        if (gtk_widget_get_parent(g_app->callRemoteLabel) == nullptr)
            set_video_box_paintable(g_app->callRemoteBox, g_app->callRemoteLabel, nullptr);
    }
    if (g_app->callLocalBox && g_app->callLocalLabel) {
        if (gtk_widget_get_parent(g_app->callLocalLabel) == nullptr)
            set_video_box_paintable(g_app->callLocalBox, g_app->callLocalLabel, nullptr);
    }
}

static void push_appsrc(GstElement *pipe, const std::string &b64) {
    if (!pipe || b64.empty()) return;
    GstElement *src = gst_bin_get_by_name(GST_BIN(pipe), "src");
    if (!src) return;
    gsize len = 0;
    guchar *raw = g_base64_decode(b64.c_str(), &len);
    if (raw && len > 0) {
        GstBuffer *buf = gst_buffer_new_wrapped(raw, len);
        gst_app_src_push_buffer(GST_APP_SRC(src), buf);
    } else {
        g_free(raw);
    }
    gst_object_unref(src);
}

// ------------------------------------------------------------ call window

static void on_call_answer(GtkButton *, gpointer) {
    core_send("{\"cmd\":\"call_answer\"}");
}
static void on_call_reject(GtkButton *, gpointer) {
    core_send("{\"cmd\":\"call_reject\"}");
    media_stop_all();
    if (g_app->callWindow) gtk_widget_set_visible(g_app->callWindow, FALSE);
}
static void on_call_hangup(GtkButton *, gpointer) {
    core_send("{\"cmd\":\"call_hangup\"}");
    media_stop_all();
    if (g_app->callWindow) gtk_widget_set_visible(g_app->callWindow, FALSE);
}
static void on_call_mute_toggled(GtkToggleButton *btn, gpointer) {
    if (g_app->suppressCallToggles) return;
    bool muted = gtk_toggle_button_get_active(btn);
    g_app->callMuted = muted;
    core_send(std::string("{\"cmd\":\"call_mute\",\"muted\":") +
              (muted ? "true" : "false") + "}");
    // Actually silence the mic pipeline too.
    if (g_app->micPipe)
        gst_element_set_state(g_app->micPipe,
                              muted ? GST_STATE_PAUSED : GST_STATE_PLAYING);
    update_call_window();
}
static void on_call_camera_toggled(GtkToggleButton *btn, gpointer) {
    if (g_app->suppressCallToggles) return;
    bool on = gtk_toggle_button_get_active(btn);
    g_app->callVideo = on;
    core_send(std::string("{\"cmd\":\"call_video\",\"on\":") +
              (on ? "true" : "false") + "}");
    if (on) {
        media_start_camera();
        media_start_remote_video();
    } else {
        stop_pipeline(&g_app->cameraPipe);
    }
    update_call_window();
}

static GtkWidget *call_button(const char *icon, const std::string &tooltip,
                              const char *cssClass, GCallback cb, bool toggle) {
    GtkWidget *btn = toggle ? gtk_toggle_button_new() : gtk_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(btn), icon);
    gtk_widget_set_tooltip_text(btn, tooltip.c_str());
    gtk_widget_add_css_class(btn, "circular");
    if (cssClass) gtk_widget_add_css_class(btn, cssClass);
    gtk_widget_set_size_request(btn, 52, 52);
    g_signal_connect(btn, toggle ? "toggled" : "clicked", cb, nullptr);
    return btn;
}

static void build_call_window() {
    if (g_app->callWindow) return;
    GtkWidget *win = gtk_window_new();
    g_app->callWindow = win;
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(g_app->window));
    gtk_window_set_default_size(GTK_WINDOW(win), 520, 560);
    gtk_window_set_title(GTK_WINDOW(win), "LinApp-WS");
    // Closing the call window hangs up instead of destroying widgets
    // that pipelines may still reference.
    g_signal_connect(win, "close-request",
                     G_CALLBACK(+[](GtkWindow *, gpointer) -> gboolean {
                         core_send("{\"cmd\":\"call_hangup\"}");
                         media_stop_all();
                         gtk_widget_set_visible(g_app->callWindow, FALSE);
                         return TRUE;
                     }), nullptr);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(box, 18); gtk_widget_set_margin_end(box, 18);
    gtk_widget_set_margin_top(box, 18); gtk_widget_set_margin_bottom(box, 18);

    g_app->callAvatarBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_halign(g_app->callAvatarBox, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(box), g_app->callAvatarBox);

    g_app->callNameLabel = gtk_label_new("");
    gtk_widget_add_css_class(g_app->callNameLabel, "title-2");
    gtk_box_append(GTK_BOX(box), g_app->callNameLabel);

    g_app->callStateLabel = gtk_label_new("");
    gtk_widget_add_css_class(g_app->callStateLabel, "dim-label");
    gtk_box_append(GTK_BOX(box), g_app->callStateLabel);

    // Remote video (big) with local preview below it.
    g_app->callRemoteBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(g_app->callRemoteBox, "video-box");
    gtk_widget_set_size_request(g_app->callRemoteBox, 440, 248);
    gtk_widget_set_hexpand(g_app->callRemoteBox, TRUE);
    gtk_widget_set_vexpand(g_app->callRemoteBox, TRUE);
    g_app->callRemoteLabel = gtk_label_new(tr("remote_video").c_str());
    g_object_ref_sink(g_app->callRemoteLabel); // kept across video-box swaps
    gtk_widget_add_css_class(g_app->callRemoteLabel, "dim-label");
    gtk_widget_set_vexpand(g_app->callRemoteLabel, TRUE);
    gtk_box_append(GTK_BOX(g_app->callRemoteBox), g_app->callRemoteLabel);
    gtk_box_append(GTK_BOX(box), g_app->callRemoteBox);

    g_app->callLocalBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(g_app->callLocalBox, "video-box");
    gtk_widget_set_size_request(g_app->callLocalBox, 176, 99);
    gtk_widget_set_halign(g_app->callLocalBox, GTK_ALIGN_END);
    g_app->callLocalLabel = gtk_label_new(tr("local_video").c_str());
    g_object_ref_sink(g_app->callLocalLabel);
    gtk_widget_add_css_class(g_app->callLocalLabel, "dim-label");
    gtk_widget_set_vexpand(g_app->callLocalLabel, TRUE);
    gtk_box_append(GTK_BOX(g_app->callLocalBox), g_app->callLocalLabel);
    gtk_box_append(GTK_BOX(box), g_app->callLocalBox);

    GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    gtk_widget_set_halign(controls, GTK_ALIGN_CENTER);
    g_app->callAnswerBtn = call_button("call-start-symbolic", tr("answer"),
                                       "suggested-action", G_CALLBACK(on_call_answer), false);
    g_app->callRejectBtn = call_button("call-stop-symbolic", tr("reject"),
                                       "destructive-action", G_CALLBACK(on_call_reject), false);
    g_app->callMuteBtn = call_button("audio-input-microphone-symbolic", tr("mute_mic"),
                                     nullptr, G_CALLBACK(on_call_mute_toggled), true);
    g_app->callCameraBtn = call_button("camera-video-symbolic", tr("camera_toggle"),
                                       nullptr, G_CALLBACK(on_call_camera_toggled), true);
    g_app->callHangupBtn = call_button("call-stop-symbolic", tr("hangup"),
                                       "destructive-action", G_CALLBACK(on_call_hangup), false);
    gtk_box_append(GTK_BOX(controls), g_app->callAnswerBtn);
    gtk_box_append(GTK_BOX(controls), g_app->callRejectBtn);
    gtk_box_append(GTK_BOX(controls), g_app->callMuteBtn);
    gtk_box_append(GTK_BOX(controls), g_app->callCameraBtn);
    gtk_box_append(GTK_BOX(controls), g_app->callHangupBtn);
    gtk_box_append(GTK_BOX(box), controls);

    gtk_window_set_child(GTK_WINDOW(win), box);
}

static std::string call_state_text() {
    std::string s;
    if (g_app->callState == "calling") s = tr("calling");
    else if (g_app->callState == "incoming")
        s = g_app->callVideo ? tr("incoming_video") : tr("incoming_call");
    else if (g_app->callState == "connecting") s = tr("call_connecting");
    else if (g_app->callState == "active") s = tr("call_active");
    else if (g_app->callState == "ended") s = tr("call_ended");
    else if (g_app->callState == "error") s = tr("call_error");
    else s = g_app->callState;
    if (g_app->callMuted) s += " · " + tr("you_muted");
    if (g_app->callPeerMuted) s += " · " + tr("peer_muted");
    return s;
}

static void update_call_window() {
    if (!g_app->callWindow) return;
    clear_box(g_app->callAvatarBox);
    const Chat *c = find_chat(g_app->callJid);
    std::string name = !g_app->callName.empty() ? g_app->callName
                                                : chat_display_name(g_app->callJid);
    gtk_box_append(GTK_BOX(g_app->callAvatarBox),
                   make_avatar(name, c ? c->avatar : "", 72));
    gtk_label_set_text(GTK_LABEL(g_app->callNameLabel), name.c_str());
    gtk_label_set_text(GTK_LABEL(g_app->callStateLabel), call_state_text().c_str());
    gtk_window_set_title(GTK_WINDOW(g_app->callWindow), name.c_str());

    bool incoming = g_app->callState == "incoming";
    gtk_widget_set_visible(g_app->callAnswerBtn, incoming);
    gtk_widget_set_visible(g_app->callRejectBtn, incoming);
    gtk_widget_set_visible(g_app->callHangupBtn, !incoming);
    gtk_widget_set_visible(g_app->callMuteBtn, !incoming);
    gtk_widget_set_visible(g_app->callCameraBtn, !incoming);
    gtk_widget_set_visible(g_app->callRemoteBox, g_app->callVideo);
    gtk_widget_set_visible(g_app->callLocalBox, g_app->callVideo);

    g_app->suppressCallToggles = true;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(g_app->callMuteBtn), g_app->callMuted);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(g_app->callCameraBtn), g_app->callVideo);
    g_app->suppressCallToggles = false;
    // Refresh tooltips for language switches.
    gtk_widget_set_tooltip_text(g_app->callAnswerBtn, tr("answer").c_str());
    gtk_widget_set_tooltip_text(g_app->callRejectBtn, tr("reject").c_str());
    gtk_widget_set_tooltip_text(g_app->callHangupBtn, tr("hangup").c_str());
    gtk_widget_set_tooltip_text(g_app->callMuteBtn, tr("mute_mic").c_str());
    gtk_widget_set_tooltip_text(g_app->callCameraBtn, tr("camera_toggle").c_str());
}

static void show_call_window() {
    build_call_window();
    update_call_window();
    gtk_window_present(GTK_WINDOW(g_app->callWindow));
}

static void start_call(bool video) {
    if (g_app->currentJid.empty()) return;
    g_app->callJid = g_app->currentJid;
    g_app->callName = chat_display_name(g_app->currentJid);
    g_app->callState = "calling";
    g_app->callVideo = video;
    g_app->callMuted = false;
    g_app->callPeerMuted = false;
    core_send("{\"cmd\":\"call_start\",\"jid\":\"" + json_escape(g_app->currentJid) +
              "\",\"video\":" + (video ? "true" : "false") + "}");
    show_call_window();
}

// ------------------------------------------------------- settings/about

struct DeviceChoice { std::string label, value; };

static std::vector<DeviceChoice> enumerate_devices(const char *klass, bool videoDevNodes) {
    std::vector<DeviceChoice> out;
    out.push_back({tr("default_device"), ""});
    GstDeviceMonitor *monitor = gst_device_monitor_new();
    gst_device_monitor_add_filter(monitor, klass, nullptr);
    if (gst_device_monitor_start(monitor)) {
        GList *devices = gst_device_monitor_get_devices(monitor);
        for (GList *l = devices; l; l = l->next) {
            GstDevice *dev = GST_DEVICE(l->data);
            gchar *name = gst_device_get_display_name(dev);
            std::string value;
            GstStructure *props = gst_device_get_properties(dev);
            if (props) {
                for (const char *field : {"device.path", "node.name", "device.name",
                                          "alsa.card_name", "object.path"}) {
                    const gchar *v = gst_structure_get_string(props, field);
                    if (v && *v && !strchr(v, ' ')) { value = v; break; }
                }
                gst_structure_free(props);
            }
            std::string label = name ? name : klass;
            if (!value.empty() && label.find(value) == std::string::npos)
                label += " (" + value + ")";
            bool dup = false;
            for (auto &c : out) if (c.label == label) dup = true;
            if (!dup) out.push_back({label, value});
            g_free(name);
        }
        g_list_free_full(devices, gst_object_unref);
        gst_device_monitor_stop(monitor);
    }
    gst_object_unref(monitor);
    if (videoDevNodes) {
        GDir *dir = g_dir_open("/dev", 0, nullptr);
        if (dir) {
            const gchar *entry;
            std::vector<std::string> nodes;
            while ((entry = g_dir_read_name(dir)) != nullptr) {
                if (g_str_has_prefix(entry, "video"))
                    nodes.push_back(std::string("/dev/") + entry);
            }
            g_dir_close(dir);
            std::sort(nodes.begin(), nodes.end());
            for (auto &n : nodes) {
                bool dup = false;
                for (auto &c : out) if (c.value == n) dup = true;
                if (!dup) out.push_back({n, n});
            }
        }
    }
    return out;
}

static GtkWidget *settingsWindow = nullptr;
static void fill_settings_window();

static void on_device_selected(GtkDropDown *dd, GParamSpec *, gpointer) {
    auto *values = static_cast<std::vector<std::string> *>(
        g_object_get_data(G_OBJECT(dd), "values"));
    const char *kind = static_cast<const char *>(g_object_get_data(G_OBJECT(dd), "kind"));
    if (!values || !kind) return;
    guint idx = gtk_drop_down_get_selected(dd);
    if (idx >= values->size()) return;
    std::string value = (*values)[idx];
    if (!strcmp(kind, "mic")) g_app->settings.mic = value;
    else if (!strcmp(kind, "speaker")) g_app->settings.speaker = value;
    else if (!strcmp(kind, "camera")) g_app->settings.camera = value;
    settings_save();
}

static gboolean refill_settings_idle(gpointer) {
    if (settingsWindow) fill_settings_window();
    return G_SOURCE_REMOVE;
}

static void on_language_selected(GtkDropDown *dd, GParamSpec *, gpointer) {
    guint idx = gtk_drop_down_get_selected(dd);
    std::string lang = idx == 1 ? "nl" : "en";
    if (lang == g_app->settings.language) return;
    g_app->settings.language = lang;
    settings_save();
    apply_language();
    g_idle_add(refill_settings_idle, nullptr);
}

static GtkWidget *make_dropdown(const std::vector<DeviceChoice> &choices,
                                const std::string &current, const char *kind) {
    GtkStringList *list = gtk_string_list_new(nullptr);
    auto *values = new std::vector<std::string>();
    guint selected = 0;
    for (size_t i = 0; i < choices.size(); i++) {
        gtk_string_list_append(list, choices[i].label.c_str());
        values->push_back(choices[i].value);
        if (choices[i].value == current) selected = (guint)i;
    }
    GtkWidget *dd = gtk_drop_down_new(G_LIST_MODEL(list), nullptr);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(dd), selected);
    gtk_widget_set_hexpand(dd, TRUE);
    g_object_set_data_full(G_OBJECT(dd), "values", values,
                           [](gpointer p) { delete static_cast<std::vector<std::string> *>(p); });
    g_object_set_data(G_OBJECT(dd), "kind", (gpointer)kind);
    g_signal_connect(dd, "notify::selected", G_CALLBACK(on_device_selected), nullptr);
    return dd;
}

static GtkWidget *settings_row(const std::string &label, GtkWidget *control) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *lbl = gtk_label_new(label.c_str());
    gtk_label_set_xalign(GTK_LABEL(lbl), 0);
    gtk_widget_set_size_request(lbl, 130, -1);
    gtk_box_append(GTK_BOX(row), lbl);
    gtk_box_append(GTK_BOX(row), control);
    return row;
}

static void fill_settings_window() {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 18); gtk_widget_set_margin_end(box, 18);
    gtk_widget_set_margin_top(box, 18); gtk_widget_set_margin_bottom(box, 18);

    GtkWidget *title = gtk_label_new(tr("settings").c_str());
    gtk_widget_add_css_class(title, "title-2");
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_box_append(GTK_BOX(box), title);

    std::vector<DeviceChoice> langs = {{"English", "en"}, {"Nederlands", "nl"}};
    GtkWidget *langDd = make_dropdown(langs, g_app->settings.language, "language");
    // Replace the generic handler with the language one.
    g_signal_handlers_disconnect_by_func(langDd, (gpointer)on_device_selected, nullptr);
    g_signal_connect(langDd, "notify::selected", G_CALLBACK(on_language_selected), nullptr);
    gtk_box_append(GTK_BOX(box), settings_row(tr("language"), langDd));
    gtk_box_append(GTK_BOX(box), settings_row(
        tr("microphone"),
        make_dropdown(enumerate_devices("Audio/Source", false), g_app->settings.mic, "mic")));
    gtk_box_append(GTK_BOX(box), settings_row(
        tr("speaker"),
        make_dropdown(enumerate_devices("Audio/Sink", false), g_app->settings.speaker, "speaker")));
    gtk_box_append(GTK_BOX(box), settings_row(
        tr("camera"),
        make_dropdown(enumerate_devices("Video/Source", true), g_app->settings.camera, "camera")));

    GtkWidget *note = gtk_label_new(
        (g_app->mockMode ? tr("mock_note") : tr("mock_off_note")).c_str());
    gtk_label_set_wrap(GTK_LABEL(note), TRUE);
    gtk_label_set_xalign(GTK_LABEL(note), 0);
    gtk_widget_add_css_class(note, "dim-label");
    gtk_box_append(GTK_BOX(box), note);

    GtkWidget *closeBtn = gtk_button_new_with_label(tr("close").c_str());
    gtk_widget_set_halign(closeBtn, GTK_ALIGN_END);
    g_signal_connect_swapped(closeBtn, "clicked",
                             G_CALLBACK(gtk_window_close), settingsWindow);
    gtk_box_append(GTK_BOX(box), closeBtn);

    gtk_window_set_child(GTK_WINDOW(settingsWindow), box);
    gtk_window_set_title(GTK_WINDOW(settingsWindow), tr("settings").c_str());
}

static void show_settings() {
    if (!settingsWindow) {
        settingsWindow = gtk_window_new();
        gtk_window_set_transient_for(GTK_WINDOW(settingsWindow),
                                     GTK_WINDOW(g_app->window));
        gtk_window_set_default_size(GTK_WINDOW(settingsWindow), 520, 340);
        g_signal_connect(settingsWindow, "destroy",
                         G_CALLBACK(+[](GtkWidget *, gpointer) { settingsWindow = nullptr; }),
                         nullptr);
    }
    fill_settings_window();
    gtk_window_present(GTK_WINDOW(settingsWindow));
}

static void show_about() {
    GtkWidget *win = gtk_window_new();
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(g_app->window));
    gtk_window_set_modal(GTK_WINDOW(win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(win), 420, 320);
    gtk_window_set_title(GTK_WINDOW(win), tr("about").c_str());
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24); gtk_widget_set_margin_bottom(box, 24);
    GtkWidget *icon = gtk_image_new_from_icon_name("chat-message-new-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 64);
    gtk_box_append(GTK_BOX(box), icon);
    GtkWidget *name = gtk_label_new("LinApp-WS");
    gtk_widget_add_css_class(name, "title-1");
    gtk_box_append(GTK_BOX(box), name);
    GtkWidget *ver = gtk_label_new((tr("version") + " 0.1.0").c_str());
    gtk_widget_add_css_class(ver, "dim-label");
    gtk_box_append(GTK_BOX(box), ver);
    GtkWidget *text = gtk_label_new(tr("about_text").c_str());
    gtk_label_set_wrap(GTK_LABEL(text), TRUE);
    gtk_label_set_justify(GTK_LABEL(text), GTK_JUSTIFY_CENTER);
    gtk_box_append(GTK_BOX(box), text);
    GtkWidget *link = gtk_link_button_new_with_label(
        "https://github.com/samdegekman2330/linapp-ws", "github.com/samdegekman2330/linapp-ws");
    gtk_widget_set_halign(link, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(box), link);
    GtkWidget *closeBtn = gtk_button_new_with_label(tr("close").c_str());
    gtk_widget_set_halign(closeBtn, GTK_ALIGN_CENTER);
    g_signal_connect_swapped(closeBtn, "clicked", G_CALLBACK(gtk_window_close), win);
    gtk_box_append(GTK_BOX(box), closeBtn);
    gtk_window_set_child(GTK_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}

// ------------------------------------------------------------- language

static GMenu *build_main_menu() {
    GMenu *menu = g_menu_new();
    g_menu_append(menu, tr("resync").c_str(), "app.resync");
    g_menu_append(menu, tr("settings").c_str(), "app.settings");
    g_menu_append(menu, tr("about").c_str(), "app.about");
    g_menu_append(menu, tr("quit").c_str(), "app.quit");
    return menu;
}

static std::string status_text() {
    if (!g_app->connText.empty()) return g_app->connText;
    std::string key = g_app->connState == "wasa-ready" ? "wasa_ready" : g_app->connState;
    std::string t = tr(key);
    if (g_app->mockMode) t += " (mock)";
    return t;
}

static void apply_language() {
    if (!g_app->window) return;
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(g_app->searchEntry),
                                          tr("search_chats").c_str());
    gtk_entry_set_placeholder_text(GTK_ENTRY(g_app->composerEntry),
                                   tr("type_message").c_str());
    gtk_widget_set_tooltip_text(g_app->refreshBtn, tr("refresh").c_str());
    gtk_widget_set_tooltip_text(g_app->sendBtn, tr("send").c_str());
    gtk_widget_set_tooltip_text(g_app->attachBtn, tr("attach").c_str());
    gtk_widget_set_tooltip_text(g_app->emojiBtn, tr("emoji").c_str());
    gtk_widget_set_tooltip_text(g_app->audioCallBtn, tr("audio_call").c_str());
    gtk_widget_set_tooltip_text(g_app->videoCallBtn, tr("video_call").c_str());
    gtk_widget_set_tooltip_text(g_app->chatMenuBtn, tr("chat_options").c_str());
    gtk_label_set_text(GTK_LABEL(g_app->qrTitle), tr("qr_title").c_str());
    gtk_label_set_text(GTK_LABEL(g_app->qrText), tr("qr_instructions").c_str());
    gtk_label_set_text(GTK_LABEL(g_app->errorTitle), tr("core_missing_title").c_str());
    gtk_label_set_text(GTK_LABEL(g_app->errorText), tr("core_missing_text").c_str());
    gtk_button_set_label(GTK_BUTTON(g_app->errorRetryBtn), tr("retry").c_str());
    gtk_label_set_text(GTK_LABEL(g_app->statusLabel), status_text().c_str());
    GMenu *menu = build_main_menu();
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(g_app->menuBtn), G_MENU_MODEL(menu));
    g_object_unref(menu);
    rebuild_chat_list();
    render_messages();
    update_chat_header();
    if (g_app->callWindow) update_call_window();
}

// ------------------------------------------------------------ core proc

static bool coreMissing = false;

static std::string find_core_path() {
    const char *env = g_getenv("LINAPP_CORE");
    if (env && *env) return env;
    gchar *exe = g_file_read_link("/proc/self/exe", nullptr);
    std::string exeDir = exe ? g_path_get_dirname(exe) : ".";
    g_free(exe);
    gchar *cwd = g_get_current_dir();
    std::vector<std::string> candidates = {
        exeDir + "/wacore",
        std::string(cwd) + "/core/wacore",
        exeDir + "/../core/wacore",
    };
    g_free(cwd);
    for (auto &c : candidates)
        if (g_file_test(c.c_str(), G_FILE_TEST_IS_EXECUTABLE)) return c;
    return "";
}

static Chat parse_chat(JsonObject *o) {
    Chat c;
    c.jid = jstr(o, "jid");
    c.name = jstr(o, "name");
    c.preview = jstr(o, "preview");
    c.avatar = jmedia(o, "avatar");
    c.ts = jint(o, "ts");
    c.unread = (int)jint(o, "unread");
    c.pinned = jbool(o, "pinned");
    c.archived = jbool(o, "archived");
    c.muted = jbool(o, "muted");
    c.group = jbool(o, "group");
    c.bot = jbool(o, "bot");
    return c;
}

static Message parse_message(JsonObject *o) {
    Message m;
    m.id = jstr(o, "id");
    m.fromMe = jbool(o, "fromMe");
    m.senderName = jstr(o, "senderName");
    m.text = jstr(o, "text");
    m.ts = jint(o, "ts");
    m.kind = jstr(o, "kind");
    m.media = jmedia(o, "media");
    if (m.kind.empty()) m.kind = m.media.empty() ? "text" : "image";
    return m;
}

static void handle_event(JsonObject *root) {
    std::string type = jstr(root, "type");
    if (type == "status") {
        g_app->connState = jstr(root, "state");
        g_app->connText = jstr(root, "text");
        gtk_label_set_text(GTK_LABEL(g_app->statusLabel), status_text().c_str());
        if (g_app->connState == "qr") {
            coreMissing = false;
            gtk_stack_set_visible_child_name(GTK_STACK(g_app->mainStack), "qr");
            std::string qr = jstr(root, "qr_png_base64");
            if (!qr.empty()) {
                GdkTexture *tex = texture_from_media(qr);
                if (tex) {
                    gtk_picture_set_paintable(GTK_PICTURE(g_app->qrPicture),
                                              GDK_PAINTABLE(tex));
                    g_object_unref(tex);
                }
                gtk_label_set_text(GTK_LABEL(g_app->qrStatus),
                                   g_app->connText.empty() ? "" : g_app->connText.c_str());
            } else {
                gtk_label_set_text(GTK_LABEL(g_app->qrStatus), tr("qr_waiting").c_str());
            }
        } else if (!coreMissing) {
            gtk_stack_set_visible_child_name(GTK_STACK(g_app->mainStack), "main");
        }
        update_chat_header();
    } else if (type == "chats") {
        JsonArray *arr = json_object_has_member(root, "chats") &&
                                 JSON_NODE_TYPE(json_object_get_member(root, "chats")) ==
                                     JSON_NODE_ARRAY
                             ? json_object_get_array_member(root, "chats") : nullptr;
        g_app->chats.clear();
        if (arr) {
            guint n = json_array_get_length(arr);
            for (guint i = 0; i < n; i++) {
                JsonNode *node = json_array_get_element(arr, i);
                if (node && JSON_NODE_TYPE(node) == JSON_NODE_OBJECT) {
                    Chat c = parse_chat(json_node_get_object(node));
                    if (!c.jid.empty()) g_app->chats.push_back(c);
                }
            }
        }
        rebuild_chat_list();
        update_chat_header();
    } else if (type == "messages") {
        std::string jid = jstr(root, "jid");
        std::vector<Message> msgs;
        if (json_object_has_member(root, "messages") &&
            JSON_NODE_TYPE(json_object_get_member(root, "messages")) == JSON_NODE_ARRAY) {
            JsonArray *arr = json_object_get_array_member(root, "messages");
            guint n = json_array_get_length(arr);
            for (guint i = 0; i < n; i++) {
                JsonNode *node = json_array_get_element(arr, i);
                if (node && JSON_NODE_TYPE(node) == JSON_NODE_OBJECT)
                    msgs.push_back(parse_message(json_node_get_object(node)));
            }
        }
        g_app->messagesByJid[jid] = msgs;
        if (jid == g_app->currentJid) render_messages();
    } else if (type == "message") {
        std::string jid = jstr(root, "jid");
        if (json_object_has_member(root, "message") &&
            JSON_NODE_TYPE(json_object_get_member(root, "message")) == JSON_NODE_OBJECT) {
            Message m = parse_message(json_object_get_object_member(root, "message"));
            auto &vec = g_app->messagesByJid[jid];
            bool dup = false;
            if (!m.id.empty())
                for (auto &old : vec) if (old.id == m.id) dup = true;
            if (!dup) vec.push_back(m);
            for (auto &c : g_app->chats) {
                if (c.jid != jid) continue;
                c.preview = m.text.empty() ? tr("attachment") : m.text;
                if (m.ts > 0) c.ts = m.ts;
                if (!m.fromMe && jid != g_app->currentJid) c.unread++;
            }
            rebuild_chat_list();
            if (jid == g_app->currentJid) render_messages();
        }
    } else if (type == "typing") {
        std::string jid = jstr(root, "jid");
        bool on = jbool(root, "on");
        if (jid == g_app->currentJid) {
            std::string text = jstr(root, "text");
            if (text.empty())
                text = chat_display_name(jid) + " " + tr("typing");
            gtk_label_set_text(GTK_LABEL(g_app->typingLabel), text.c_str());
            gtk_revealer_set_reveal_child(GTK_REVEALER(g_app->typingRevealer), on);
        }
    } else if (type == "call") {
        std::string state = jstr(root, "state");
        std::string jid = jstr(root, "jid");
        std::string name = jstr(root, "name");
        std::string text = jstr(root, "text");
        if (!jid.empty()) g_app->callJid = jid;
        if (!name.empty()) g_app->callName = name;
        g_app->callState = state;
        if (json_object_has_member(root, "video")) g_app->callVideo = jbool(root, "video");
        if (json_object_has_member(root, "muted")) g_app->callMuted = jbool(root, "muted");
        if (json_object_has_member(root, "peerMuted"))
            g_app->callPeerMuted = jbool(root, "peerMuted");
        if (state == "ended" || state == "error") {
            media_stop_all();
            if (g_app->callWindow) gtk_widget_set_visible(g_app->callWindow, FALSE);
            toast(text.empty() ? call_state_text() : text);
        } else {
            show_call_window();
            if (state == "calling" || state == "connecting" || state == "active")
                media_start_for_call();
            if (!text.empty())
                gtk_label_set_text(GTK_LABEL(g_app->callStateLabel), text.c_str());
        }
    } else if (type == "audio_out") {
        if (!g_app->speakerPipe && !g_app->callState.empty() &&
            g_app->callState != "ended" && g_app->callState != "error")
            media_start_speaker();
        push_appsrc(g_app->speakerPipe, jstr(root, "data"));
    } else if (type == "video_out") {
        if (!g_app->remoteVideoPipe && g_app->callWindow &&
            gtk_widget_get_visible(g_app->callWindow))
            media_start_remote_video();
        push_appsrc(g_app->remoteVideoPipe, jstr(root, "data"));
    } else if (type == "error") {
        toast(jstr(root, "text"));
    } else if (type == "sent") {
        // Message echo arrives separately as a "message" event.
    }
}

static void core_read_line(GObject *source, GAsyncResult *res, gpointer) {
    GError *err = nullptr;
    gsize len = 0;
    gchar *line = g_data_input_stream_read_line_finish(
        G_DATA_INPUT_STREAM(source), res, &len, &err);
    if (err) g_error_free(err);
    if (!line) {
        // Core exited / EOF.
        g_app->connState = "disconnected";
        g_app->connText = "";
        if (g_app->statusLabel)
            gtk_label_set_text(GTK_LABEL(g_app->statusLabel), status_text().c_str());
        toast(tr("disconnected"));
        g_clear_object(&g_app->coreStdout);
        g_app->coreStdin = nullptr;
        g_clear_object(&g_app->core);
        return;
    }
    if (len > 0) {
        JsonParser *parser = json_parser_new();
        GError *perr = nullptr;
        if (json_parser_load_from_data(parser, line, len, &perr)) {
            JsonNode *rootNode = json_parser_get_root(parser);
            if (rootNode && JSON_NODE_TYPE(rootNode) == JSON_NODE_OBJECT)
                handle_event(json_node_get_object(rootNode));
        } else if (perr) {
            g_warning("LinApp-WS: ignoring non-JSON core line: %s", perr->message);
            g_error_free(perr);
        }
        g_object_unref(parser);
    }
    g_free(line);
    if (g_app->coreStdout)
        g_data_input_stream_read_line_async(g_app->coreStdout, G_PRIORITY_DEFAULT,
                                            nullptr, core_read_line, nullptr);
}

static void spawn_core() {
    if (g_app->core) return;
    std::string path = find_core_path();
    if (path.empty() || !g_file_test(path.c_str(), G_FILE_TEST_IS_EXECUTABLE)) {
        coreMissing = true;
        g_app->connState = "disconnected";
        gtk_stack_set_visible_child_name(GTK_STACK(g_app->mainStack), "error");
        gtk_label_set_text(GTK_LABEL(g_app->statusLabel), tr("core_missing_title").c_str());
        return;
    }
    GSubprocessLauncher *launcher = g_subprocess_launcher_new(
        GSubprocessFlags(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE));
    const char *argv[3] = {path.c_str(), nullptr, nullptr};
    if (g_app->mockMode) argv[1] = "--mock";
    GError *err = nullptr;
    GSubprocess *proc = g_subprocess_launcher_spawnv(launcher, argv, &err);
    g_object_unref(launcher);
    if (!proc) {
        coreMissing = true;
        if (err) { toast(err->message); g_error_free(err); }
        gtk_stack_set_visible_child_name(GTK_STACK(g_app->mainStack), "error");
        return;
    }
    coreMissing = false;
    g_app->core = proc;
    g_app->coreStdin = g_subprocess_get_stdin_pipe(proc);
    GInputStream *out = g_subprocess_get_stdout_pipe(proc);
    g_app->coreStdout = g_data_input_stream_new(out);
    // Audio/video base64 lines can be long.
    g_data_input_stream_set_newline_type(g_app->coreStdout,
                                         G_DATA_STREAM_NEWLINE_TYPE_LF);
    gtk_stack_set_visible_child_name(GTK_STACK(g_app->mainStack), "main");
    g_data_input_stream_read_line_async(g_app->coreStdout, G_PRIORITY_DEFAULT,
                                        nullptr, core_read_line, nullptr);
}

// ------------------------------------------------------------ main window

static const char *CSS =
    ".chat-name { font-weight: bold; }"
    ".unread-badge { background-color: #25d366; color: white; border-radius: 999px;"
    "  padding: 1px 7px; font-size: 0.8em; font-weight: bold; }"
    ".unread-time { color: #25d366; font-weight: bold; }"
    ".bubble { border-radius: 12px; padding: 7px 10px; }"
    ".bubble-own { background-color: #d9fdd3; color: #111b21; }"
    ".bubble-other { background-color: @card_bg_color; color: @card_fg_color;"
    "  box-shadow: 0 1px 1px rgba(0,0,0,0.12); }"
    ".bubble-image { border-radius: 8px; }"
    ".date-separator { background-color: alpha(@window_fg_color, 0.12);"
    "  border-radius: 999px; padding: 3px 12px; font-size: 0.85em; }"
    ".typing-pill { background-color: alpha(@window_fg_color, 0.10);"
    "  border-radius: 999px; padding: 4px 14px; font-style: italic; }"
    ".video-box { background-color: #111; border-radius: 12px; }"
    ".video-box label { color: #ccc; }"
    ".qr-frame { background-color: white; border-radius: 16px; padding: 16px; }";

static void on_refresh_clicked(GtkButton *, gpointer) {
    core_send("{\"cmd\":\"refresh\"}");
}
static void on_audio_call_clicked(GtkButton *, gpointer) { start_call(false); }
static void on_video_call_clicked(GtkButton *, gpointer) { start_call(true); }
static void on_search_changed(GtkSearchEntry *, gpointer) { rebuild_chat_list(); }
static void on_retry_clicked(GtkButton *, gpointer) { spawn_core(); }

static void action_resync(GSimpleAction *, GVariant *, gpointer) {
    core_send("{\"cmd\":\"resync\"}");
}
static void action_settings(GSimpleAction *, GVariant *, gpointer) { show_settings(); }
static void action_about(GSimpleAction *, GVariant *, gpointer) { show_about(); }
static void action_quit(GSimpleAction *, GVariant *, gpointer) {
    core_send("{\"cmd\":\"quit\"}");
    g_application_quit(G_APPLICATION(g_app->gtkApp));
}

static gboolean on_window_close(GtkWindow *, gpointer) {
    core_send("{\"cmd\":\"quit\"}");
    media_stop_all();
    return FALSE;
}

static GtkWidget *icon_button(const char *icon) {
    GtkWidget *btn = gtk_button_new_from_icon_name(icon);
    gtk_widget_add_css_class(btn, "flat");
    return btn;
}

static void activate(GtkApplication *app, gpointer) {
    if (g_app->window) {
        gtk_window_present(GTK_WINDOW(g_app->window));
        return;
    }
    g_app->gtkApp = app;

    GtkCssProvider *css = gtk_css_provider_new();
    std::string cssText = CSS;
    if (adw_style_manager_get_dark(adw_style_manager_get_default()))
        cssText += ".bubble-own { background-color: #005c4b; color: #e9edef; }"
                   ".bubble-other { background-color: #202c33; color: #e9edef; }";
    gtk_css_provider_load_from_string(css, cssText.c_str());
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(), GTK_STYLE_PROVIDER(css),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *window = adw_application_window_new(app);
    g_app->window = window;
    gtk_window_set_title(GTK_WINDOW(window), "LinApp-WS");
    gtk_window_set_default_size(GTK_WINDOW(window), 1100, 720);
    g_signal_connect(window, "close-request", G_CALLBACK(on_window_close), nullptr);

    // Actions + menu
    const GActionEntry actions[] = {
        {"resync", action_resync, nullptr, nullptr, nullptr, {0}},
        {"settings", action_settings, nullptr, nullptr, nullptr, {0}},
        {"about", action_about, nullptr, nullptr, nullptr, {0}},
        {"quit", action_quit, nullptr, nullptr, nullptr, {0}},
    };
    g_action_map_add_action_entries(G_ACTION_MAP(app), actions,
                                    G_N_ELEMENTS(actions), nullptr);
    const char *quitAccels[] = {"<Control>q", nullptr};
    gtk_application_set_accels_for_action(app, "app.quit", quitAccels);

    GtkWidget *toolbar = adw_toolbar_view_new();
    GtkWidget *header = adw_header_bar_new();
    g_app->refreshBtn = icon_button("view-refresh-symbolic");
    g_signal_connect(g_app->refreshBtn, "clicked", G_CALLBACK(on_refresh_clicked), nullptr);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), g_app->refreshBtn);
    g_app->menuBtn = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(g_app->menuBtn), "open-menu-symbolic");
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), g_app->menuBtn);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar), header);

    // ---- main page: paned chat list | conversation
    GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_position(GTK_PANED(paned), 330);
    gtk_paned_set_shrink_start_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_shrink_end_child(GTK_PANED(paned), FALSE);

    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_size_request(left, 270, -1);
    g_app->searchEntry = gtk_search_entry_new();
    gtk_widget_set_margin_start(g_app->searchEntry, 10);
    gtk_widget_set_margin_end(g_app->searchEntry, 10);
    gtk_widget_set_margin_top(g_app->searchEntry, 10);
    gtk_widget_set_margin_bottom(g_app->searchEntry, 6);
    g_signal_connect(g_app->searchEntry, "search-changed",
                     G_CALLBACK(on_search_changed), nullptr);
    gtk_box_append(GTK_BOX(left), g_app->searchEntry);

    GtkWidget *listScroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(listScroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(listScroll, TRUE);
    g_app->chatList = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(g_app->chatList), GTK_SELECTION_SINGLE);
    gtk_widget_add_css_class(g_app->chatList, "navigation-sidebar");
    g_signal_connect(g_app->chatList, "row-selected", G_CALLBACK(on_row_selected), nullptr);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(listScroll), g_app->chatList);
    gtk_box_append(GTK_BOX(left), listScroll);

    g_app->statusLabel = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(g_app->statusLabel), 0);
    gtk_widget_add_css_class(g_app->statusLabel, "dim-label");
    gtk_widget_add_css_class(g_app->statusLabel, "caption");
    gtk_widget_set_margin_start(g_app->statusLabel, 12);
    gtk_widget_set_margin_top(g_app->statusLabel, 6);
    gtk_widget_set_margin_bottom(g_app->statusLabel, 8);
    gtk_box_append(GTK_BOX(left), g_app->statusLabel);
    gtk_paned_set_start_child(GTK_PANED(paned), left);

    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *chatHeader = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_margin_start(chatHeader, 12);
    gtk_widget_set_margin_end(chatHeader, 8);
    gtk_widget_set_margin_top(chatHeader, 8);
    gtk_widget_set_margin_bottom(chatHeader, 8);
    g_app->chatAvatarBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_append(GTK_BOX(chatHeader), g_app->chatAvatarBox);
    GtkWidget *nameBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_valign(nameBox, GTK_ALIGN_CENTER);
    g_app->chatNameLabel = gtk_label_new("LinApp-WS");
    gtk_label_set_xalign(GTK_LABEL(g_app->chatNameLabel), 0);
    gtk_widget_add_css_class(g_app->chatNameLabel, "heading");
    g_app->chatStatusLabel = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(g_app->chatStatusLabel), 0);
    gtk_widget_add_css_class(g_app->chatStatusLabel, "dim-label");
    gtk_widget_add_css_class(g_app->chatStatusLabel, "caption");
    gtk_box_append(GTK_BOX(nameBox), g_app->chatNameLabel);
    gtk_box_append(GTK_BOX(nameBox), g_app->chatStatusLabel);
    gtk_box_append(GTK_BOX(chatHeader), nameBox);
    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(spacer, TRUE);
    gtk_box_append(GTK_BOX(chatHeader), spacer);
    g_app->audioCallBtn = icon_button("call-start-symbolic");
    g_signal_connect(g_app->audioCallBtn, "clicked",
                     G_CALLBACK(on_audio_call_clicked), nullptr);
    gtk_box_append(GTK_BOX(chatHeader), g_app->audioCallBtn);
    g_app->videoCallBtn = icon_button("camera-video-symbolic");
    g_signal_connect(g_app->videoCallBtn, "clicked",
                     G_CALLBACK(on_video_call_clicked), nullptr);
    gtk_box_append(GTK_BOX(chatHeader), g_app->videoCallBtn);
    g_app->chatMenuBtn = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(g_app->chatMenuBtn),
                                  "view-more-symbolic");
    gtk_widget_add_css_class(g_app->chatMenuBtn, "flat");
    gtk_box_append(GTK_BOX(chatHeader), g_app->chatMenuBtn);
    gtk_box_append(GTK_BOX(right), chatHeader);
    gtk_box_append(GTK_BOX(right), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));

    g_app->msgScroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(g_app->msgScroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(g_app->msgScroll, TRUE);
    g_app->msgBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_margin_top(g_app->msgBox, 8);
    gtk_widget_set_margin_bottom(g_app->msgBox, 8);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(g_app->msgScroll), g_app->msgBox);
    gtk_box_append(GTK_BOX(right), g_app->msgScroll);

    g_app->typingRevealer = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(g_app->typingRevealer),
                                     GTK_REVEALER_TRANSITION_TYPE_SLIDE_UP);
    GtkWidget *pillBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_halign(pillBox, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(pillBox, 4);
    gtk_widget_set_margin_bottom(pillBox, 4);
    g_app->typingLabel = gtk_label_new("");
    gtk_widget_add_css_class(g_app->typingLabel, "typing-pill");
    gtk_box_append(GTK_BOX(pillBox), g_app->typingLabel);
    gtk_revealer_set_child(GTK_REVEALER(g_app->typingRevealer), pillBox);
    gtk_box_append(GTK_BOX(right), g_app->typingRevealer);

    GtkWidget *composer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_start(composer, 10);
    gtk_widget_set_margin_end(composer, 10);
    gtk_widget_set_margin_top(composer, 6);
    gtk_widget_set_margin_bottom(composer, 10);
    g_app->attachBtn = icon_button("mail-attachment-symbolic");
    g_signal_connect(g_app->attachBtn, "clicked", G_CALLBACK(on_attach_clicked), nullptr);
    gtk_box_append(GTK_BOX(composer), g_app->attachBtn);
    g_app->emojiBtn = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(g_app->emojiBtn),
                                  "face-smile-symbolic");
    gtk_widget_add_css_class(g_app->emojiBtn, "flat");
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(g_app->emojiBtn), make_emoji_popover());
    gtk_box_append(GTK_BOX(composer), g_app->emojiBtn);
    g_app->composerEntry = gtk_entry_new();
    gtk_widget_set_hexpand(g_app->composerEntry, TRUE);
    g_signal_connect(g_app->composerEntry, "activate",
                     G_CALLBACK(on_entry_activate), nullptr);
    gtk_box_append(GTK_BOX(composer), g_app->composerEntry);
    g_app->sendBtn = gtk_button_new_from_icon_name("mail-send-symbolic");
    gtk_widget_add_css_class(g_app->sendBtn, "suggested-action");
    gtk_widget_add_css_class(g_app->sendBtn, "circular");
    g_signal_connect(g_app->sendBtn, "clicked", G_CALLBACK(on_send_clicked), nullptr);
    gtk_box_append(GTK_BOX(composer), g_app->sendBtn);
    gtk_box_append(GTK_BOX(right), composer);
    gtk_paned_set_end_child(GTK_PANED(paned), right);

    // ---- QR page
    GtkWidget *qrBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_set_halign(qrBox, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(qrBox, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_start(qrBox, 24); gtk_widget_set_margin_end(qrBox, 24);
    g_app->qrTitle = gtk_label_new("");
    gtk_widget_add_css_class(g_app->qrTitle, "title-1");
    gtk_box_append(GTK_BOX(qrBox), g_app->qrTitle);
    GtkWidget *qrFrame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(qrFrame, "qr-frame");
    gtk_widget_set_halign(qrFrame, GTK_ALIGN_CENTER);
    g_app->qrPicture = gtk_picture_new();
    gtk_widget_set_size_request(g_app->qrPicture, 280, 280);
    gtk_widget_set_vexpand(qrFrame, FALSE);
    gtk_picture_set_can_shrink(GTK_PICTURE(g_app->qrPicture), TRUE);
    gtk_picture_set_content_fit(GTK_PICTURE(g_app->qrPicture), GTK_CONTENT_FIT_CONTAIN);
    gtk_box_append(GTK_BOX(qrFrame), g_app->qrPicture);
    gtk_box_append(GTK_BOX(qrBox), qrFrame);
    g_app->qrText = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(g_app->qrText), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(g_app->qrText), 52);
    gtk_label_set_justify(GTK_LABEL(g_app->qrText), GTK_JUSTIFY_CENTER);
    gtk_box_append(GTK_BOX(qrBox), g_app->qrText);
    g_app->qrStatus = gtk_label_new("");
    gtk_widget_add_css_class(g_app->qrStatus, "dim-label");
    gtk_box_append(GTK_BOX(qrBox), g_app->qrStatus);

    // ---- error page
    GtkWidget *errBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_set_halign(errBox, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(errBox, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_start(errBox, 24); gtk_widget_set_margin_end(errBox, 24);
    GtkWidget *errIcon = gtk_image_new_from_icon_name("dialog-warning-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(errIcon), 64);
    gtk_box_append(GTK_BOX(errBox), errIcon);
    g_app->errorTitle = gtk_label_new("");
    gtk_widget_add_css_class(g_app->errorTitle, "title-1");
    gtk_box_append(GTK_BOX(errBox), g_app->errorTitle);
    g_app->errorText = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(g_app->errorText), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(g_app->errorText), 64);
    gtk_label_set_selectable(GTK_LABEL(g_app->errorText), TRUE);
    gtk_widget_set_can_focus(g_app->errorText, FALSE);
    gtk_box_append(GTK_BOX(errBox), g_app->errorText);
    g_app->errorRetryBtn = gtk_button_new_with_label("");
    gtk_widget_add_css_class(g_app->errorRetryBtn, "suggested-action");
    gtk_widget_add_css_class(g_app->errorRetryBtn, "pill");
    gtk_widget_set_halign(g_app->errorRetryBtn, GTK_ALIGN_CENTER);
    g_signal_connect(g_app->errorRetryBtn, "clicked",
                     G_CALLBACK(on_retry_clicked), nullptr);
    gtk_box_append(GTK_BOX(errBox), g_app->errorRetryBtn);

    g_app->mainStack = gtk_stack_new();
    gtk_stack_set_transition_type(GTK_STACK(g_app->mainStack),
                                  GTK_STACK_TRANSITION_TYPE_CROSSFADE);
    gtk_stack_add_named(GTK_STACK(g_app->mainStack), paned, "main");
    gtk_stack_add_named(GTK_STACK(g_app->mainStack), qrBox, "qr");
    gtk_stack_add_named(GTK_STACK(g_app->mainStack), errBox, "error");

    g_app->toastOverlay = adw_toast_overlay_new();
    adw_toast_overlay_set_child(ADW_TOAST_OVERLAY(g_app->toastOverlay),
                                g_app->mainStack);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar), g_app->toastOverlay);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(window), toolbar);

    apply_language();
    update_chat_header();
    render_messages();
    gtk_window_present(GTK_WINDOW(window));
    spawn_core();
}

int main(int argc, char **argv) {
    gst_init(&argc, &argv);
    g_app = new App();
    g_mutex_init(&g_app->coreMutex);
    const char *mock = g_getenv("LINAPP_MOCK");
    g_app->mockMode = mock && !strcmp(mock, "1");
    settings_load();

    AdwApplication *app = adw_application_new("com.sama.linapp_ws",
                                              G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), nullptr);
    int status = g_application_run(G_APPLICATION(app), argc, argv);
    media_stop_all();
    g_object_unref(app);
    return status;
}
