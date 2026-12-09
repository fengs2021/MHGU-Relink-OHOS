// SPDX-License-Identifier: MIT
// PC cloud saves (runtime/cloud_ui.h): JianguoYun WebDAV through the Rust library. The panel is drawn inside the
// ordinary overlay frame, so it has the same mouse/keyboard handling as Settings and the encyclopedia.
#include "cloud_ui.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define mkdir_one(p) _mkdir(p)
#else
#include <unistd.h>
#define mkdir_one(p) mkdir(p, 0755)
#endif

#include "imgui.h"
#include "cloud.h"
#include "config.h"
#include "save_layout.h"
#include "settings_locale.h"

static std::atomic<bool> g_busy{false};
static std::mutex g_lock;
static std::string g_status;
struct UiItem { CloudItem item; bool xx; };
static std::vector<UiItem> g_items;

static char g_email[128], g_password[128];

static const char *T(const char *english) { return settings_text(config_language(), english); }

static void mkdirs(const char *path) {
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *q = tmp + 1; *q; q++)
        if (*q == '/' || *q == '\\') {
            char c = *q;
            *q = 0;
            mkdir_one(tmp);
            *q = c;
        }
    mkdir_one(tmp);
}

static void load_ini(void) {
    FILE *f = fopen("cloud.ini", "rb");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "email=", 6)) snprintf(g_email, sizeof g_email, "%s", line + 6);
        else if (!strncmp(line, "password=", 9)) snprintf(g_password, sizeof g_password, "%s", line + 9);
    }
    fclose(f);
}

static void save_ini(void) {
    FILE *f = fopen("cloud.ini.tmp", "wb");
    if (!f) return;
    fprintf(f, "email=%s\npassword=%s\n", g_email, g_password);
    fclose(f);
    remove("cloud.ini");
    rename("cloud.ini.tmp", "cloud.ini");
}

static void set_status(const char *s) {
    std::lock_guard<std::mutex> l(g_lock);
    g_status = s ? s : "";
}

static std::string save_file(void) {
    char slot[1200];
    save_layout_slot("save_0", slot, sizeof slot);
    return std::string(slot) + "/system";
}

static void start_test(void) {
    if (g_busy.exchange(true)) return;
    save_ini();
    std::string user = g_email, pass = g_password;
    std::thread([user, pass]() {
        char why[512] = "";
        int r = cloud_test(user.c_str(), pass.c_str(), why, sizeof why);
        set_status(r == 0 ? T("Connected to JianguoYun.")
                          : (why[0] ? why : T("Connection failed.")));
        g_busy = false;
    }).detach();
}

static void start_list(void) {
    if (g_busy.exchange(true)) return;
    save_ini();
    std::string user = g_email, pass = g_password;
    std::thread([user, pass]() {
        CloudItem gu[200], xx[200];
        int ngu = 0, nxx = 0;
        char why_gu[512] = "", why_xx[512] = "";
        int rgu = cloud_list(user.c_str(), pass.c_str(), "MHGU", gu, 200, &ngu, why_gu, sizeof why_gu);
        int rxx = cloud_list(user.c_str(), pass.c_str(), "MHXX", xx, 200, &nxx, why_xx, sizeof why_xx);
        {
            std::lock_guard<std::mutex> l(g_lock);
            g_items.clear();
            if (rgu == 0) for (int i = 0; i < ngu; i++) g_items.push_back({gu[i], false});
            if (rxx == 0) for (int i = 0; i < nxx; i++) g_items.push_back({xx[i], true});
            int total = (int)g_items.size();
            if (rgu != 0 && rxx != 0) g_status = why_gu[0] ? why_gu : (why_xx[0] ? why_xx : T("Could not list the cloud folders."));
            else g_status = total ? T("Cloud saves loaded.") : T("No cloud saves yet.");
        }
        g_busy = false;
    }).detach();
}

static void start_upload(void) {
    if (g_busy.exchange(true)) return;
    save_ini();
    std::string user = g_email, pass = g_password, path = save_file();
    char stamp[64];
    time_t now = time(nullptr);
    struct tm tm;
#ifdef _WIN32
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    strftime(stamp, sizeof stamp, "OHOS_MHGU_%Y%m%d_%H%M%S.zip", &tm);  // (the platform prefix: PC / Android / OHOS)
    std::string name = stamp;
    std::thread([user, pass, path, name]() {
        char why[512] = "";
        int r = cloud_upload(user.c_str(), pass.c_str(), "MHGU", path.c_str(), "", name.c_str(), why, sizeof why);
        set_status(r == 0 ? T("Uploaded and read back: the cloud save matches.") : (why[0] ? why : T("Upload failed.")));
        g_busy = false;
    }).detach();
}

static void start_download(const std::string &name, bool xx) {
    if (g_busy.exchange(true)) return;
    save_ini();
    std::string user = g_email, pass = g_password, live = save_file();
    char slot[1200];
    save_layout_slot("save_0", slot, sizeof slot);
    mkdirs(slot);
    std::string pending = std::string(slot) + "/.cloud-pending";
    std::thread([user, pass, name, pending, live, xx]() {
        char why[512] = "";
        int r = cloud_download(user.c_str(), pass.c_str(), xx ? "MHXX" : "MHGU", name.c_str(), pending.c_str(),
                               xx ? live.c_str() : "", why, sizeof why);
        set_status(r == 0 ? T(xx ? "Downloaded and converted from MHXX. Restart the game to apply it (Settings > Restart)."
                                : "Downloaded and verified. Restart the game to apply it (Settings > Restart).")
                          : (why[0] ? why : T("Download failed.")));
        g_busy = false;
    }).detach();
}

void cloud_prepare(void) { load_ini(); }

// The widgets, without a window of their own: the Settings menu's Cloud page draws them in its list child.
void cloud_draw_contents(void) {
    ImGui::TextWrapped("%s", T("JianguoYun WebDAV. Use an application password, not your account password. The save is checked before it is written; a downloaded restore is applied at the next start."));
    ImGui::Separator();
    ImGui::TextUnformatted(T("Uploads go to /MH存档/MHGU. MHXX saves from the 3DS app are listed too and converted when downloaded."));
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##email", T("JianguoYun email"), g_email, sizeof g_email);
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##password", T("Application password"), g_password, sizeof g_password,
                             ImGuiInputTextFlags_Password);
    if (ImGui::Button(T("Test connection"))) start_test();
    ImGui::SameLine();
    if (ImGui::Button(T("Upload current save"))) start_upload();
    ImGui::SameLine();
    if (ImGui::Button(T("Refresh list"))) start_list();
    if (g_busy) ImGui::SameLine(), ImGui::TextUnformatted(T("Working..."));
    ImGui::Separator();

    std::vector<UiItem> items;
    std::string status;
    {
        std::lock_guard<std::mutex> l(g_lock);
        items = g_items;
        status = g_status;
    }
    float width = ImGui::GetContentRegionAvail().x;
    if (items.empty()) {
        ImGui::TextUnformatted(status.empty() ? T("No cloud saves loaded. Press Refresh list.") : status.c_str());
    } else {
        ImGui::TextUnformatted(T("Cloud saves (newest first)"));
        if (ImGui::BeginTable("cloud-items", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY,
                              ImVec2(0, std::max(120.f, ImGui::GetContentRegionAvail().y * .55f)))) {
            ImGui::TableSetupColumn(T("Name"), ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn(T("Date"), ImGuiTableColumnFlags_WidthFixed, width * .22f);
            ImGui::TableSetupColumn(T("Size"), ImGuiTableColumnFlags_WidthFixed, width * .09f);
            ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, width * .16f);
            ImGui::TableHeadersRow();
            for (int i = 0; i < (int)items.size(); i++) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                if (items[i].xx) ImGui::TextUnformatted(("MHXX (3DS) · " + std::string(items[i].item.name)).c_str());
                else ImGui::TextUnformatted(items[i].item.name);
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(items[i].item.modified);
                ImGui::TableNextColumn();
                ImGui::Text("%.1f KB", items[i].item.size / 1024.0);
                ImGui::TableNextColumn();
                if (ImGui::Button((std::string(T("Download")) + "##" + std::to_string(i)).c_str()) && !g_busy)
                    start_download(items[i].item.name, items[i].xx);
            }
            ImGui::EndTable();
        }
    }
    if (!status.empty() && !items.empty()) ImGui::TextWrapped("%s", status.c_str());
}


