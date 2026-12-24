#include "rf_remotes.h"
#include "core/display.h"
#include "core/led_control.h"
#include "core/mykeyboard.h"
#include "core/sd_functions.h"
#include "core/utils.h"
#include "rf_scan.h"
#include "rf_send.h"
#include <algorithm>
#include <globals.h>

#define RF_REMOTES_DIR "/BruceRF"
#define RF_REMOTES_MAX 60 // keeps the menu, and the memory it takes, bounded
// Frames per click. The default (4) lasts about 0.1 s with a 12-bit code, much less than a
// finger on a real remote. 20 is the most rf_protocol_encode() accepts.
#define RF_REMOTES_REPEAT 20

// Used by loopEmulate() to store the advanced rolling-code counter (rf_send.cpp).
extern FS *filesystem;
extern String filepath;
extern uint8_t num_signal_repeat; // frames sent per code

struct RfRemote {
    FS *fs;
    String path;
    String name;
};

static String remote_display_name(const String &path) {
    String name = path.substring(path.lastIndexOf('/') + 1);
    name = name.substring(0, name.lastIndexOf('.'));
    name.replace('_', ' ');
    return name;
}

String rf_remote_file_name(String name) {
    String out;
    name.trim();
    for (unsigned int i = 0; i < name.length(); i++) {
        char c = name[i];
        if (c == ' ') out += '_';
        else if (isalnum((unsigned char)c) || c == '-' || c == '_') out += c;
    }
    return out;
}

static void list_remotes(FS &fs, const char *suffix, std::vector<RfRemote> &out) {
    if (!fs.exists(RF_REMOTES_DIR)) return;
    File dir = fs.open(RF_REMOTES_DIR);
    if (!dir || !dir.isDirectory()) return;
    bool isDir = false;
    String path = dir.getNextFileName(&isDir);
    while (path != "" && out.size() < RF_REMOTES_MAX) {
        String lower = path;
        lower.toLowerCase();
        String file = path.substring(path.lastIndexOf('/') + 1);
        if (!isDir && lower.endsWith(".sub") && !file.startsWith("."))
            out.push_back({&fs, path, remote_display_name(path) + suffix});
        path = dir.getNextFileName(&isDir);
    }
    dir.close();
}

static std::vector<RfRemote> load_remotes() {
    std::vector<RfRemote> remotes;
    list_remotes(LittleFS, "", remotes);
    if (setupSdCard()) list_remotes(SD, " (SD)", remotes);
    std::sort(remotes.begin(), remotes.end(), [](const RfRemote &a, const RfRemote &b) {
        String x = a.name, y = b.name;
        x.toLowerCase();
        y.toLowerCase();
        return x < y;
    });
    return remotes;
}

static bool confirm(const char *question, const char *yes) {
    bool ok = false;
    options = {
        {"Cancel", []() {}          },
        {yes,      [&]() { ok = true; }},
    };
    loopOptions(options, MENU_TYPE_SUBMENU, question);
    return ok && !homeRequested();
}

static void send_remote(const RfRemote &remote) {
    rf_clear_nav_state(); // a pending Esc would cut the file short while reading it
    RfCodes code{};
    if (!readSubFile(remote.fs, remote.path, code)) {
        displayError("Cannot read " + remote.name, true);
        return;
    }
    if (code.frequency == 0 || code.protocol == "") {
        displayError("Not a valid signal", true);
        return;
    }

    if (rf_is_rolling_code(code)) {
        if (!confirm("Rolling code", "Send anyway")) return;
        if (code.protocol == "KeeLoq") {
            // This screen advances the counter and writes it back to the file.
            filesystem = remote.fs;
            filepath = remote.path;
            rf_clear_nav_state();
            loopEmulate(code);
            filesystem = NULL;
            filepath = "";
            return;
        }
    }
    blinkLed();
    const uint8_t previousRepeat = num_signal_repeat;
    if (!rf_is_rolling_code(code)) num_signal_repeat = RF_REMOTES_REPEAT;
    txSubFile(code);
    num_signal_repeat = previousRepeat;
}

static void rename_remote(const RfRemote &remote) {
    String typed = keyboard(remote_display_name(remote.path), 24, "Remote name:");
    if (typed == "\x1B") return;
    String name = rf_remote_file_name(typed);
    if (name == "") {
        displayError("Invalid name", true);
        return;
    }
    String target = String(RF_REMOTES_DIR) + "/" + name + ".sub";
    if (target == remote.path) return;
    if (remote.fs->exists(target)) displayError("Name already used", true);
    else if (!remote.fs->rename(remote.path, target)) displayError("Rename failed", true);
}

static void edit_remotes() {
    while (!homeRequested()) {
        std::vector<RfRemote> remotes = load_remotes();
        if (remotes.empty()) return;

        int chosen = -1;
        options = {};
        for (size_t i = 0; i < remotes.size(); i++)
            options.emplace_back(remotes[i].name, [&chosen, i]() { chosen = i; });
        loopOptions(options, MENU_TYPE_SUBMENU, "Edit remote");
        if (chosen < 0 || homeRequested()) return;

        const RfRemote &remote = remotes[chosen];
        int action = 0;
        options = {
            {"Rename", [&]() { action = 1; }},
            {"Delete", [&]() { action = 2; }},
            {"Back",   []() {}              },
        };
        loopOptions(options, MENU_TYPE_SUBMENU, remote.name.c_str());
        if (homeRequested()) return;
        if (action == 1) rename_remote(remote);
        if (action == 2 && confirm(("Delete " + remote.name + "?").c_str(), "Delete") &&
            !remote.fs->remove(remote.path))
            displayError("Delete failed", true);
    }
}

void rf_my_remotes() {
    int index = 0;
    while (!homeRequested()) {
        std::vector<RfRemote> remotes = load_remotes();
        if (remotes.empty()) {
            displayInfo("No saved remotes. Use Scan/copy", true);
            break;
        }

        int chosen = -1;
        bool edit = false;
        options = {};
        for (size_t i = 0; i < remotes.size(); i++)
            options.emplace_back(remotes[i].name, [&chosen, i]() { chosen = i; });
        options.emplace_back("Edit", [&]() { edit = true; });

        loopOptions(options, MENU_TYPE_SUBMENU, "My Remotes", index);
        if (homeRequested()) break;
        if (edit) {
            edit_remotes();
            index = 0;
        } else if (chosen >= 0) {
            send_remote(remotes[chosen]);
            rf_clear_nav_state();
            index = chosen; // ready to send again
        } else break;
    }
    returnToMenu = true;
}
