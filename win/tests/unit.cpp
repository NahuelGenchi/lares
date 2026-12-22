// SPDX-FileCopyrightText: 2026 Nahuel Genchi
// SPDX-License-Identifier: GPL-2.0-or-later
extern "C" {
#include "art.h"
}
#include "cli.h"
#include "config.h"
#include "crash_view.h"
#include "devices.h"
#include "filetypes_reg.h"
#include "helper.h"
extern "C" {
#include "journal.h"
#include "journal_win.h"
}
#include "hid_win.h"
#include "hw.h"
#include "livelight.h"
#include "pad.h"
#include "programs.h"
#include "remote.h"
#include "share_win.h"
#include "shell_prefs.h"
#include "theme.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <fstream>
#include <sstream>

#include <shlobj.h>
#include <shobjidl.h>

static int failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        ++failures; \
    } \
} while (0)

// The tests' keys live under HKCU\Software\Lares, which Lares itself uses
// only for its file types' Capabilities (issue #159): removed again when the
// tests leave it empty.
static void remove_empty_lares_key()
{
    HKEY k;
    DWORD subkeys = 1, values = 1;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Lares", 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    RegQueryInfoKeyW(k, nullptr, nullptr, nullptr, &subkeys, nullptr, nullptr, &values, nullptr, nullptr, nullptr,
                     nullptr);
    RegCloseKey(k);
    if (subkeys == 0 && values == 0) RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Lares");
}

// The helper's start-up entry through the change journal (issue #133), on a
// test key and a journal of the test's own: never the real Run key.
static void test_pad_autostart()
{
    wchar_t temp[MAX_PATH], journal_path[MAX_PATH], key[96], target[160];
    GetTempPathW(MAX_PATH, temp);
    swprintf(journal_path, MAX_PATH, L"%lslares-unit-journal-%lu.log", temp, GetCurrentProcessId());
    swprintf(key, 96, L"Software\\Lares\\PadAutostartTest-%lu", GetCurrentProcessId());
    swprintf(target, 160, L"HKCU\\%ls|LaresPad", key);
    DeleteFileW(journal_path);
    RegDeleteTreeW(HKEY_CURRENT_USER, key);

    auto value = [&](std::wstring& out) {
        wchar_t text[260];
        DWORD size = sizeof text;
        if (RegGetValueW(HKEY_CURRENT_USER, key, L"LaresPad", RRF_RT_REG_SZ, nullptr, text, &size) != ERROR_SUCCESS)
            return false;
        out = text;
        return true;
    };
    lares_journal j;
    lares_journal_undo_result r = {};
    std::wstring now;
    lares_journal_open(&j, journal_path);
    lares_journal_add_backend(&j, &lares_journal_registry);

    // Off with no entry: nothing written, nothing journalled.
    CHECK(lares::pad_autostart_apply(&j, target, false, L"\"pad.exe\""));
    CHECK(!value(now) && lares_journal_list(&j, nullptr, nullptr) == 0);

    // On, then on again with the same command, then off.
    CHECK(lares::pad_autostart_apply(&j, target, true, L"\"pad.exe\""));
    CHECK(value(now) && now == L"\"pad.exe\"");
    CHECK(lares::pad_autostart_apply(&j, target, true, L"\"pad.exe\""));
    CHECK(lares_journal_list(&j, nullptr, nullptr) == 1);
    CHECK(lares::pad_autostart_apply(&j, target, false, L"\"pad.exe\""));
    CHECK(!value(now) && lares_journal_list(&j, nullptr, nullptr) == 2);
    CHECK(lares::pad_autostart_apply(&j, target, true, L"\"other\\pad.exe\""));
    CHECK(lares_journal_undo(&j, nullptr, 0, 0, &r) && r.failed == 0);
    CHECK(!value(now)); // undone all the way back to no entry

    // An entry made by a Lares from before the journal: written down as
    // Lares' own, so that undo removes it instead of putting it back.
    RegSetKeyValueW(HKEY_CURRENT_USER, key, L"LaresPad", REG_SZ, L"\"old\\pad.exe\"", 28);
    CHECK(lares::pad_autostart_apply(&j, target, true, L"\"new\\pad.exe\""));
    CHECK(value(now) && now == L"\"new\\pad.exe\"");
    CHECK(lares_journal_undo(&j, nullptr, 0, 0, &r) && r.failed == 0);
    CHECK(!value(now));

    DeleteFileW(journal_path);
    RegDeleteTreeW(HKEY_CURRENT_USER, key);
    remove_empty_lares_key();
}

// The program's name from a crash report's file name, as Settings shows it.
static void test_crash_names()
{
    CHECK(lares::crash_program_from_name(L"lares-20261127-153012.txt") == L"lares");
    CHECK(lares::crash_program_from_name(L"lares-pad-20261127-153012.txt") == L"lares-pad");
    CHECK(lares::crash_program_from_name(L"lares-guard-20261127-153012.txt") == L"lares-guard");
    CHECK(lares::crash_program_from_name(L"notes.txt") == L"a Lares program");
    CHECK(lares::crash_program_from_name(L"lares-2026112x-153012.txt") == L"a Lares program");
    CHECK(lares::crash_program_from_name(L"-20261127-153012.txt") == L"a Lares program");
}

static void test_cli()
{
    const char* a0[] = { "lares" };
    auto o = lares::parse_cli(1, a0, "1", nullptr, "dark", "settings");
    CHECK(o.action == lares::CliAction::Window);
    CHECK(o.dry_run == true);
    CHECK(o.dry_stream == false);
    CHECK(o.color_scheme == "dark");
    CHECK(o.section == "settings");

    const char* a1[] = { "lares", "--section", "hardware" };
    o = lares::parse_cli(3, a1, nullptr, nullptr, nullptr, "overview");
    CHECK(o.action == lares::CliAction::Window);
    CHECK(o.section == "hardware");

    const char* a2[] = { "lares", "home" };
    CHECK(lares::parse_cli(2, a2).action == lares::CliAction::Home);

    const char* a3[] = { "lares", "remote" };
    CHECK(lares::parse_cli(2, a3).action == lares::CliAction::Remote);

    const char* a4[] = { "lares", "status" };
    CHECK(lares::parse_cli(2, a4).action == lares::CliAction::Status);

    const char* a5[] = { "lares", "restore" };
    CHECK(lares::parse_cli(2, a5).action == lares::CliAction::Restore);

    const char* a6[] = { "lares", "--help" };
    CHECK(lares::parse_cli(2, a6).action == lares::CliAction::Help);

    const char* a7[] = { "lares", "--section" };
    CHECK(lares::parse_cli(2, a7).action == lares::CliAction::Error);

    const char* a8[] = { "lares", "bogus" };
    CHECK(lares::parse_cli(2, a8).action == lares::CliAction::Error);

    const char* a9[] = { "lares", "undo" };
    CHECK(lares::parse_cli(2, a9).action == lares::CliAction::Undo);

    // --safe stands anywhere and goes with anything else.
    CHECK(!lares::parse_cli(1, a0).safe);
    const char* s1[] = { "lares", "--safe" };
    o = lares::parse_cli(2, s1);
    CHECK(o.safe && o.action == lares::CliAction::Window);
    const char* s2[] = { "lares", "--safe", "--section", "settings" };
    o = lares::parse_cli(4, s2);
    CHECK(o.safe && o.action == lares::CliAction::Window && o.section == "settings");
    const char* s3[] = { "lares", "status", "--safe" };
    o = lares::parse_cli(3, s3);
    CHECK(o.safe && o.action == lares::CliAction::Status);
    const char* s4[] = { "lares", "--safe", "bogus" };
    o = lares::parse_cli(3, s4);
    CHECK(o.safe && o.action == lares::CliAction::Error);
}

static void test_theme()
{
    auto home_l = lares::palette_for(false, false);
    auto rem_l = lares::palette_for(false, true);
    auto home_d = lares::palette_for(true, false);
    auto rem_d = lares::palette_for(true, true);

    // Home is warm (red > blue), Remote is blue (blue > red).
    CHECK(home_l.accent.r > home_l.accent.b);
    CHECK(rem_l.accent.b > rem_l.accent.r);
    CHECK(home_d.accent.r > home_d.accent.b);
    CHECK(rem_d.accent.b > rem_d.accent.r);

    // Lerp endpoints match exactly.
    auto p0 = lares::palette_lerp(home_l, rem_l, 0.0f);
    auto p1 = lares::palette_lerp(home_l, rem_l, 1.0f);
    CHECK(std::fabs(p0.bg.r - home_l.bg.r) < 1e-5f);
    CHECK(std::fabs(p1.bg.b - rem_l.bg.b) < 1e-5f);

    // Easing bounds and monotonicity.
    CHECK(lares::ease_out_cubic_css(0.0f) == 0.0f);
    CHECK(lares::ease_out_cubic_css(1.0f) == 1.0f);
    float mid = lares::ease_out_cubic_css(0.5f);
    CHECK(mid > 0.5f && mid < 1.0f);

    // COLORREF is 0x00BBGGRR.
    uint32_t cr = lares::rgba_to_colorref({ 1.0f, 0.5f, 0.0f, 1.0f });
    CHECK((cr & 0xff) == 0xff);
    CHECK(((cr >> 16) & 0xff) == 0x00);
}

static void test_config()
{
    // Defaults match Linux src/pad/padconf.c
    lares::PadPrefs def = lares::parse_pad_ini("");
    CHECK(def.low_level == 20);
    CHECK(def.alerts == true);
    CHECK(def.notices == true);
    CHECK(def.keep_awake == false);
    CHECK(def.idle_disconnect == false);
    CHECK(def.idle_minutes == 15);
    CHECK(def.topbar == false);
    CHECK(def.topbar_level == false);
    CHECK(def.topbar_hide == false);
    CHECK(def.background == true);
    CHECK(def.key_light == "own");
    CHECK(def.share_original_media == false);
    CHECK(lares::serialize_pad_ini(def).find("[share]") == std::string::npos);

    lares::PadPrefs media_orig;
    media_orig.share_original_media = true;
    std::string media_ini = lares::serialize_pad_ini(media_orig);
    CHECK(media_ini.find("[share]\nmedia-format=original\n") != std::string::npos);
    CHECK(lares::parse_pad_ini(media_ini).share_original_media == true);
    CHECK(lares::parse_pad_ini("[share]\nmedia-format=compatible\n").share_original_media == false);

    // Round-trip custom settings + clamping
    lares::PadPrefs custom;
    custom.low_level = 35;
    custom.alerts = false;
    custom.notices = true;
    custom.keep_awake = true;
    custom.idle_disconnect = true;
    custom.idle_minutes = 30;
    custom.topbar = true;
    custom.topbar_level = true;
    custom.topbar_hide = true;
    custom.background = false;
    custom.key_light = "breathing";
    custom.key_rgb[0] = 0x12;
    custom.key_rgb[1] = 0xab;
    custom.key_rgb[2] = 0xef;

    std::string ini = lares::serialize_pad_ini(custom);
    lares::PadPrefs back = lares::parse_pad_ini(ini);
    CHECK(back.low_level == 35);
    CHECK(back.alerts == false);
    CHECK(back.notices == true);
    CHECK(back.keep_awake == true);
    CHECK(back.idle_disconnect == true);
    CHECK(back.idle_minutes == 30);
    CHECK(back.topbar == true);
    CHECK(back.topbar_level == true);
    CHECK(back.topbar_hide == true);
    CHECK(back.background == false);
    CHECK(back.key_light == "breathing");
    CHECK(back.key_rgb[0] == 0x12 && back.key_rgb[1] == 0xab && back.key_rgb[2] == 0xef);

    // Out-of-range integers clamp safely
    lares::PadPrefs clamped = lares::parse_pad_ini("[pad]\nlow-battery-level=999\nidle-disconnect-minutes=0\n");
    CHECK(clamped.low_level == 50);
    CHECK(clamped.idle_minutes == 1);

    // Settings > Accessibility > Size: 100% unless saved, kept only when it differs
    CHECK(def.size == 100);
    CHECK(lares::serialize_pad_ini(def).find("[window]") == std::string::npos);
    lares::PadPrefs larger;
    larger.size = 130;
    std::string with_size = lares::serialize_pad_ini(larger);
    CHECK(with_size.find("[window]\nsize=130\n") != std::string::npos);
    CHECK(lares::parse_pad_ini(with_size).size == 130);
    CHECK(lares::parse_pad_ini("[window]\nsize=20\n").size == lares::kSizeMin);
    CHECK(lares::parse_pad_ini("[window]\nsize=400\n").size == lares::kSizeMax);
    CHECK(lares::parse_pad_ini("[window]\nsize=big\n").size == 100);
    CHECK(lares::parse_pad_ini("[pad]\nsize=120\n").size == 100);
    for (int i = 0; i < lares::kSizeChoices; ++i) {
        CHECK(lares::kSizePercents[i] >= lares::kSizeMin && lares::kSizePercents[i] <= lares::kSizeMax);
    }
}

static void test_shared_art()
{
    CHECK(ART_OVERVIEW[0] != nullptr);
    CHECK(ART_CHIP[0] != nullptr);
    CHECK(ART_GAMEPAD[0] != nullptr);
    CHECK(ART_HEADPHONES[0] != nullptr);
    CHECK(ART_KEYBOARD[0] != nullptr);
    CHECK(ART_MOUSE[0] != nullptr);
    CHECK(ART_LAPTOP[0] != nullptr);
    CHECK(ART_SLIDERS[0] != nullptr);
}

static void test_hw_helpers()
{
    constexpr uint64_t GiB = 1073741824ULL;
    CHECK(lares::format_bytes(0) == "0.0 GB");
    CHECK(lares::format_bytes(2ULL * GiB) == "2.0 GB");
    CHECK(lares::format_bytes(16ULL * GiB) == "16 GB");
    CHECK(lares::format_bytes(1536ULL * GiB) == "1.5 TB");

    CHECK(lares::clean_cpu_name("Intel(R) Core(TM) i5-8400 CPU @ 2.80GHz") == "Intel Core i5-8400");
    CHECK(lares::clean_cpu_name("   ") == "Processor");
    CHECK(lares::clean_gpu_name("AMD Radeon (TM) R9 380 Series") == "AMD Radeon R9 380");

    CHECK(lares::meter_filled_blocks(-1.0, 14) == 0);
    CHECK(lares::meter_filled_blocks(0.0, 14) == 0);
    CHECK(lares::meter_filled_blocks(0.01, 14) == 1);
    CHECK(lares::meter_filled_blocks(0.5, 14) == 7);
    CHECK(lares::meter_filled_blocks(1.0, 14) == 14);

    CHECK(lares::graph_step_height(0.0f, 18) == 0);
    CHECK(lares::graph_step_height(0.01f, 18) == 1);
    CHECK(lares::graph_step_height(0.5f, 18) == 9);
    CHECK(lares::graph_step_height(1.0f, 18) == 18);

    lares::GraphRing ring;
    CHECK(ring.len == 0);
    ring.push(0.25);
    ring.push(0.75);
    CHECK(ring.len == 2);
    CHECK(std::fabs(ring.latest(0) - 0.75f) < 1e-5f);
    CHECK(std::fabs(ring.latest(1) - 0.25f) < 1e-5f);
}

static void test_remote_helpers()
{
    int w = 0, h = 0;
    double r = 0.0;
    CHECK(lares::parse_screen_spec("1920x1080@75", w, h, r));
    CHECK(w == 1920 && h == 1080 && std::fabs(r - 75.0) < 1e-5);
    CHECK(lares::parse_screen_spec("1680x1050", w, h, r));
    CHECK(w == 1680 && h == 1050 && std::fabs(r - 60.0) < 1e-5);
    CHECK(!lares::parse_screen_spec("invalid", w, h, r));

    CHECK(lares::describe_screen_mode(1920, 1080, 75.0) == "1920 \xC3\x97 1080 \xC2\xB7 75 Hz");
    CHECK(lares::remote_describe(lares::RemoteItem::Screen, "leave") == "Not changed");
    CHECK(lares::remote_describe(lares::RemoteItem::Sunshine, "on") == "On");
    CHECK(lares::remote_describe(lares::RemoteItem::Tailscale, "off") == "Off");

    // Apply order: Home stops Sunshine first and Tailscale last; Remote does the opposite.
    const auto* home_ord = lares::remote_apply_order(lares::RemoteMode::Home);
    CHECK(home_ord[0] == lares::RemoteItem::Sunshine);
    CHECK(home_ord[1] == lares::RemoteItem::Screen);
    CHECK(home_ord[2] == lares::RemoteItem::Tailscale);

    const auto* rem_ord = lares::remote_apply_order(lares::RemoteMode::Remote);
    CHECK(rem_ord[0] == lares::RemoteItem::Tailscale);
    CHECK(rem_ord[1] == lares::RemoteItem::Screen);
    CHECK(rem_ord[2] == lares::RemoteItem::Sunshine);

    // lares.ini round-trip
    lares::RemoteConfig cfg;
    cfg.mode = lares::RemoteMode::Remote;
    cfg.mode_known = true;
    cfg.ready = true;
    cfg.value(lares::RemoteMode::Home, lares::RemoteItem::Screen) = "1920x1080@75";
    cfg.value(lares::RemoteMode::Remote, lares::RemoteItem::Screen) = "1680x1050@60";
    std::string ini = lares::serialize_lares_ini(cfg);
    lares::RemoteConfig back = lares::parse_lares_ini(ini);
    CHECK(back.mode_known && back.mode == lares::RemoteMode::Remote);
    CHECK(back.ready == true);
    CHECK(back.value(lares::RemoteMode::Home, lares::RemoteItem::Screen) == "1920x1080@75");
    CHECK(back.value(lares::RemoteMode::Remote, lares::RemoteItem::Screen) == "1680x1050@60");
    CHECK(back.value(lares::RemoteMode::Home, lares::RemoteItem::Sunshine) == "off");
    CHECK(back.value(lares::RemoteMode::Remote, lares::RemoteItem::Sunshine) == "on");

    // Sunshine state and log detection
    CHECK(!lares::sunshine_state_has_paired_device("{\"named_devices\": []}"));
    CHECK(lares::sunshine_state_has_paired_device("{\"named_devices\": [{\"name\":\"Mac\"}]}"));
    CHECK(lares::sunshine_log_is_streaming("Info: CLIENT CONNECTED\n"));
    CHECK(!lares::sunshine_log_is_streaming("Info: CLIENT CONNECTED\nInfo: CLIENT DISCONNECTED\n"));
}

static void test_hyperx_and_hidpp()
{
    // HyperX Pulsefire Haste 2 Wireless receiver and cable models
    const auto* rx = lares::hyperx_model(0x03f0, 0x0f98);
    const auto* cb = lares::hyperx_model(0x03f0, 0x0d97);
    CHECK(rx != nullptr && rx->receiver);
    CHECK(cb != nullptr && !cb->receiver);
    const lares::HyperxModel* plugged[] = { rx, cb };
    CHECK(lares::hyperx_on_cable(rx, plugged, 2));

    // Battery & event parse
    uint8_t batt_rep[64] = { 0x51, 0x02, 85, 1 };
    int lvl = 0; bool chg = false;
    CHECK(lares::hyperx_battery_parse(batt_rep, 64, &lvl, &chg));
    CHECK(lvl == 85 && chg == true);

    lares::HyperxState hx;
    lares::hyperx_sample(&hx);
    lares::MouseSettings ms;
    lares::hyperx_decode(rx, &hx, &ms);
    CHECK(ms.stages == 5 && ms.active == 2 && ms.dpi[2] == 1600);
    CHECK(ms.rate == 1000 && ms.lift_mm == 1 && ms.brightness == 100);

    lares::MouseSettings want = ms;
    want.active = 3;
    want.dpi[3] = 3600;
    want.rate = 500;
    want.lift_mm = 2;
    want.brightness = 50;
    want.light = lares::LightEffect::Solid;
    want.rgb[0] = 0x10; want.rgb[1] = 0x20; want.rgb[2] = 0x30;

    uint8_t pkts[lares::kHyperxBlocks][lares::kHyperxReport];
    int n_pkts = lares::hyperx_packets(&hx, &want, 0, pkts);
    CHECK(n_pkts == 4);
    for (int i = 0; i < n_pkts; ++i) lares::hyperx_apply(&hx, pkts[i]);
    lares::MouseSettings after;
    lares::hyperx_decode(rx, &hx, &after);
    CHECK(after.active == 3 && after.dpi[3] == 3600 && after.rate == 500);
    CHECK(after.lift_mm == 2 && after.brightness == 50 && after.light == lares::LightEffect::Solid);
    CHECK(lares::hyperx_shows(&ms, &after));

    // Logitech G715 HID++ 2.0 allowlist safety gate, CRC-16, and profile codecs
    const auto* gm = lares::hidpp_model(0xc547, 0x40a2);
    CHECK(gm != nullptr && gm->levels == 5);

    // Allowed: reading root feature and writing whole sector 0x0001
    const uint8_t ok_sec[6] = { 0x00, 0x01, 0x00, 0x00, 0x00, 0xff };
    CHECK(lares::hidpp_allowed(lares::HIDPP_PROFILES, 6, ok_sec, 6));
    // Refused: writing sector 0 (directory) or ROM (0x0100)
    const uint8_t bad_sec0[6] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0xff };
    const uint8_t bad_rom[6]  = { 0x01, 0x01, 0x00, 0x00, 0x00, 0xff };
    CHECK(!lares::hidpp_allowed(lares::HIDPP_PROFILES, 6, bad_sec0, 6));
    CHECK(!lares::hidpp_allowed(lares::HIDPP_PROFILES, 6, bad_rom, 6));
    // Refused: unknown feature (e.g. firmware update 0x00c2)
    CHECK(!lares::hidpp_allowed(0x00c2, 0, nullptr, 0));

    lares::HidppKeyboard hk;
    lares::hidpp_sample(&hk);
    CHECK(hk.has_profile && hk.has_brightness);
    CHECK(lares::hidpp_sector_valid(hk.profile, hk.profile_size));

    lares::KeyboardSettings ks;
    lares::hidpp_decode(&hk, gm, &ks);
    CHECK(ks.brightness == 12 && ks.dim_s == 60 && ks.off_s == 300);
    CHECK(ks.startup == true && ks.shutdown == false);

    // Rewrite onboard profile lighting to Wave and timers to 120s / 600s
    uint8_t updated[lares::kHidppSectorMax];
    lares::HidppLighting wave_l = { lares::KeyLight::Wave, { 0, 0, 0 } };
    CHECK(lares::hidpp_profile_lit(hk.profile, hk.profile_size, &wave_l, updated));
    CHECK(lares::hidpp_profile_timed(updated, hk.profile_size, 120, 600, updated));
    CHECK(lares::hidpp_sector_valid(updated, hk.profile_size));

    lares::HidppKeyboard hk2 = hk;
    lares::hidpp_decode_profile(updated, hk.profile_size, &hk2);
    CHECK(hk2.light.effect == lares::KeyLight::Wave);
    CHECK(hk2.dim_s == 120 && hk2.off_s == 600);
    CHECK(lares::hidpp_dark_after(120, 600) == 480);
}

static void test_pad_map_and_controller()
{
    // 1. Parse sample map and real data/pad/controller.txt
    const char* mini =
        "; comment line\n"
        ".#aAH(\n"
        "+=bBY)\n";
    lares::PadMap map;
    std::string err;
    CHECK(lares::pad_map_parse(mini, std::strlen(mini), map, &err));
    CHECK(map.width == 6 && map.height == 2);
    CHECK(lares::pad_cell_paint(map.at(0, 0), 0, 0) == lares::PadPaint::None);
    CHECK(lares::pad_cell_paint(map.at(1, 0), 0, 0) == lares::PadPaint::Line);
    // Button A area: None -> Seen -> Lit
    CHECK(lares::pad_cell_paint(map.at(2, 0), 0, 0) == lares::PadPaint::None);
    CHECK(lares::pad_cell_paint(map.at(2, 0), 0, lares::pb_bit(lares::PB_A)) == lares::PadPaint::Seen);
    CHECK(lares::pad_cell_paint(map.at(2, 0), lares::pb_bit(lares::PB_A), 0) == lares::PadPaint::Lit);
    // Button A glyph is cut out when held
    CHECK(lares::pad_cell_paint(map.at(3, 0), 0, 0) == lares::PadPaint::Line);
    CHECK(lares::pad_cell_paint(map.at(3, 0), lares::pb_bit(lares::PB_A), 0) == lares::PadPaint::None);
    // Xbox logo glyph lights itself
    CHECK(lares::pad_cell_paint(map.at(4, 0), 0, 0) == lares::PadPaint::Line);
    CHECK(lares::pad_cell_paint(map.at(4, 0), lares::pb_bit(lares::PB_XBOX), 0) == lares::PadPaint::Lit);
    CHECK(lares::pad_cell_paint(map.at(4, 0), 0, lares::pb_bit(lares::PB_XBOX)) == lares::PadPaint::Seen);

    // Reject uneven row length or unknown legend char
    const char* bad_len = ".#\n.#.\n";
    CHECK(!lares::pad_map_parse(bad_len, std::strlen(bad_len), map, &err));
    const char* bad_ch = ".?\n";
    CHECK(!lares::pad_map_parse(bad_ch, std::strlen(bad_ch), map, &err));

    // Load real data/pad/controller.txt from repo root or parent
    std::ifstream f("../data/pad/controller.txt", std::ios::binary);
    if (!f.is_open()) f.open("../../data/pad/controller.txt", std::ios::binary);
    if (!f.is_open()) f.open("data/pad/controller.txt", std::ios::binary);
    CHECK(f.is_open());
    if (f.is_open()) {
        std::ostringstream ss;
        ss << f.rdbuf();
        std::string txt = ss.str();
        lares::PadMap full;
        CHECK(lares::pad_map_parse(txt.data(), txt.size(), full, &err));
        CHECK(full.width == 216 && full.height == 162);
        CHECK(full.gauges[0].x1 > full.gauges[0].x0);
        CHECK(full.gauges[1].x1 > full.gauges[1].x0);
    }

    // 2. Nickname sanitization & keyed hash
    CHECK(lares::pad_clean_nickname("   Blue   pad  \n ") == "Blue pad");
    CHECK(lares::pad_clean_nickname("1234567890123456789012345678901234567890").size() == 32);
    std::string k1 = lares::pad_nickname_key("address aa:bb:cc", "salt-1");
    std::string k2 = lares::pad_nickname_key("address aa:bb:cc", "salt-2");
    CHECK(k1.size() == 64 && k1 != k2);

    // 3. Battery stages & formatting
    lares::PadBattery bat;
    bat.known = true;
    bat.percentage = 85.0;
    bat.state = 1; // charging
    CHECK(lares::pad_battery_charging(bat));
    CHECK(lares::pad_battery_low_stage(bat, 20) == 0);
    CHECK(lares::pad_battery_text(bat) == "85% \xC2\xB7 Charging");
    bat.state = 2;
    bat.percentage = 15.0;
    CHECK(lares::pad_battery_low_stage(bat, 20) == 1);
    bat.percentage = 10.0;
    CHECK(lares::pad_battery_low_stage(bat, 20) == 2);

    // 4. Stick rest & drift tracker
    lares::StickTracker st;
    lares::stick_feed(st, 0.02, -0.01, 1000);
    CHECK(!st.has_rest);
    lares::stick_feed(st, 0.02, -0.01, 1650);
    CHECK(st.has_rest && !lares::stick_drifting(st));

    lares::StickTracker drift_st;
    lares::stick_feed(drift_st, 0.18, 0.0, 2000);
    lares::stick_feed(drift_st, 0.18, 0.0, 2700);
    CHECK(drift_st.has_rest && lares::stick_drifting(drift_st));
}

static void test_helper()
{
    lares::PadPrefs prefs;
    CHECK(lares::padconf_needs_helper(prefs));
    prefs.background = false;
    CHECK(!lares::padconf_needs_helper(prefs));
    prefs.background = true;
    prefs.alerts = false;
    prefs.notices = false;
    CHECK(!lares::padconf_needs_helper(prefs));
    // Disconnecting idle controllers isn't done on Windows (issue #170): a
    // pad.ini that has it on starts no helper and reads no controller for it,
    // and keeps it when saved again.
    lares::PadPrefs idle = lares::parse_pad_ini(
        "[pad]\nlow-battery-alerts=false\nconnection-notices=false\nidle-disconnect=true\nidle-disconnect-minutes=10\n");
    CHECK(idle.background && idle.idle_disconnect && idle.idle_minutes == 10);
    CHECK(!lares::padconf_needs_helper(idle));
    CHECK(!lares::padconf_needs_live_input(idle));
    std::string idle_ini = lares::serialize_pad_ini(idle);
    CHECK(idle_ini.find("idle-disconnect=true\nidle-disconnect-minutes=10\n") != std::string::npos);
    idle.keep_awake = true;
    CHECK(lares::padconf_needs_helper(idle));
    CHECK(lares::padconf_needs_live_input(idle));

    prefs.key_light = "cycle";
    CHECK(lares::padconf_needs_helper(prefs));
    CHECK(!lares::padconf_needs_live_input(prefs));

    std::vector<lares::PadInfo> pads;
    prefs.topbar = true;
    prefs.topbar_hide = true;
    CHECK(!lares::helper_should_show_tray_icon(pads, prefs));
    prefs.topbar_hide = false;
    CHECK(lares::helper_should_show_tray_icon(pads, prefs));
    CHECK(lares::helper_tooltip_text(pads, prefs) == "Lares \xC2\xB7 No controller connected");

    lares::PadInfo p;
    p.path = "xinput-0";
    p.name = "Xbox Wireless Controller";
    p.connection = lares::PadConnection::Bluetooth;
    p.battery.known = true;
    p.battery.percentage = 15.0;
    p.battery.state = 2;
    pads.push_back(p);

    prefs.topbar_level = true;
    CHECK(lares::helper_tooltip_text(pads, prefs) == "Lares \xC2\xB7 Xbox Wireless Controller (15%)");

    std::string title, body;
    lares::helper_format_connection_notice(p, true, title, body);
    CHECK(title == "Xbox Wireless Controller connected");
    CHECK(body == "Bluetooth \xC2\xB7 15%");

    lares::helper_format_battery_alert(p, 1, title, body);
    CHECK(title == "Xbox Wireless Controller battery low");
    CHECK(body == "15% left. Charge it or change its batteries soon.");

    p.battery.percentage = 10.0;
    lares::helper_format_battery_alert(p, 2, title, body);
    CHECK(title == "Xbox Wireless Controller battery very low");
    CHECK(body == "10% left. Charge it or change its batteries before it switches off.");

    lares::PadState s0{}, s1{};
    s1.lx = 0.05f;
    CHECK(!lares::helper_state_has_activity(s0, s1));
    s1.lx = 0.30f;
    CHECK(lares::helper_state_has_activity(s0, s1));
}

static void test_hidpp_allowed_matrix()
{
    // Verify every HID++ 2.0 function ID & payload shape used by win/src/devices.cpp
    const uint8_t sw_get[1] = { 0x00 };
    const uint8_t sw_take_fw[3] = { 0x01, 0x00, 0x06 };
    const uint8_t sw_take_sw[3] = { 0x01, 0x03, 0x06 };
    const uint8_t sw_rel[3] = { 0x01, 0x00, 0x00 };
    CHECK(lares::hidpp_allowed(lares::HIDPP_RGB_EFFECTS, 5, sw_get, 1));
    CHECK(lares::hidpp_allowed(lares::HIDPP_RGB_EFFECTS, 5, sw_take_fw, 3));
    CHECK(lares::hidpp_allowed(lares::HIDPP_RGB_EFFECTS, 5, sw_take_sw, 3));
    CHECK(lares::hidpp_allowed(lares::HIDPP_RGB_EFFECTS, 5, sw_rel, 3));
    CHECK(!lares::hidpp_allowed(lares::HIDPP_RGB_EFFECTS, 8, sw_get, 1));

    const uint8_t nv_get_start[3] = { 0x00, 0x00, 0x01 };
    const uint8_t nv_get_shut[3] = { 0x00, 0x00, 0x40 };
    CHECK(lares::hidpp_allowed(lares::HIDPP_RGB_EFFECTS, 3, nv_get_start, 3));
    CHECK(lares::hidpp_allowed(lares::HIDPP_RGB_EFFECTS, 3, nv_get_shut, 3));
    CHECK(!lares::hidpp_allowed(lares::HIDPP_RGB_EFFECTS, 12, nv_get_start, 3));

    lares::HidppNv nv;
    nv.known = true;
    uint8_t nv_set[lares::kHidppNvLen] = {};
    lares::hidpp_nv_encode(lares::kHidppNvStartup, true, &nv, nv_set);
    CHECK(lares::hidpp_allowed(lares::HIDPP_RGB_EFFECTS, 3, nv_set, sizeof(nv_set)));
    lares::hidpp_nv_encode(lares::kHidppNvShutdown, false, &nv, nv_set);
    CHECK(lares::hidpp_allowed(lares::HIDPP_RGB_EFFECTS, 3, nv_set, sizeof(nv_set)));

    uint8_t fx_set[13] = { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
    CHECK(lares::hidpp_allowed(lares::HIDPP_RGB_EFFECTS, 1, fx_set, 13));
    fx_set[12] = 0; // non-volatile must be rejected
    CHECK(!lares::hidpp_allowed(lares::HIDPP_RGB_EFFECTS, 1, fx_set, 13));

    CHECK(lares::key_light_from_name("off") == lares::KeyLight::Off);
    CHECK(lares::key_light_from_name("solid") == lares::KeyLight::Solid);
    CHECK(lares::key_light_from_name("breathing") == lares::KeyLight::Breathing);
    CHECK(lares::key_light_from_name("cycle") == lares::KeyLight::Cycle);
    CHECK(lares::key_light_from_name("own") == lares::KeyLight::Own);
    CHECK(lares::key_light_from_name("") == lares::KeyLight::Own);
}

static void test_config_escaping_and_pad_shutdown()
{
    // Verify backslash + tab escaping in nickname values round-trips cleanly
    lares::PadPrefs p;
    p.nicknames["k1"] = "Player\\One\tXbox Wireless Controller";
    std::string text = lares::serialize_pad_ini(p);
    lares::PadPrefs p2 = lares::parse_pad_ini(text);
    CHECK(p2.nicknames["k1"] == "Player\\One\tXbox Wireless Controller");

    // Verify destroying PadManager while rumble/find is active does not UAF or hang
    {
        lares::PadManager pm(true);
        pm.rumble_async("xinput-0", 80, 40, 2000);
        pm.toggle_find_controller("xinput-0");
    }
}

/* What the helper tells the keyboard next, from what it says (issue #92):
 * the sequence the G715 was seen to send while the helper held its lights. */
static void test_livelight_steps()
{
    using lares::HidppLive;
    lares::HidppEvent idle, active, up, down;
    idle.kind = lares::HidppEventKind::Idle;
    active.kind = lares::HidppEventKind::Active;
    up.kind = lares::HidppEventKind::Link;
    up.linked = true;
    down.kind = lares::HidppEventKind::Link;
    down.linked = false;

    // A setting while nothing is held takes the lights; while dark, it shows dimmed.
    auto c = lares::livelight_on_conf(HidppLive::Active, false);
    CHECK(c.state == HidppLive::Take && c.again);
    c = lares::livelight_on_conf(HidppLive::Dark, true);
    CHECK(c.state == HidppLive::Idle && c.again && c.held);
    c = lares::livelight_on_conf(HidppLive::Active, true);
    CHECK(c.state == HidppLive::Active);

    // Left alone: half strength; again while dark: stays dark, answered again.
    auto s = lares::livelight_on_event(HidppLive::Active, true, idle);
    CHECK(s.state == HidppLive::Idle && s.again && s.held);
    s = lares::livelight_on_event(HidppLive::Dark, true, idle);
    CHECK(s.state == HidppLive::Dark && s.again);

    // A key after dark brings it back at full strength and stops the dark timer.
    s = lares::livelight_on_event(HidppLive::Dark, true, active);
    CHECK(s.state == HidppLive::Active && s.again && s.stop_dark);

    // Events while nothing is held aren't answered.
    s = lares::livelight_on_event(HidppLive::Take, false, idle);
    CHECK(!s.again);
    s = lares::livelight_on_event(HidppLive::Take, false, active);
    CHECK(!s.again);

    // Gone: nothing held; back: taken again.
    s = lares::livelight_on_event(HidppLive::Idle, true, down);
    CHECK(!s.held && !s.again && s.stop_dark);
    s = lares::livelight_on_event(HidppLive::Idle, false, up);
    CHECK(s.state == HidppLive::Take && s.again && !s.held);
}

static void test_key_change_plan()
{
    lares::HidppKeyboard k;
    lares::hidpp_sample(&k);
    lares::KeyboardSettings base;
    lares::hidpp_decode(&k, lares::hidpp_model(0xc547, 0x40a2), &base);
    lares::KeyChange c;

    // A live effect goes nowhere near the keyboard: the helper plays it.
    lares::KeyboardSettings want = base;
    want.light = lares::KeyLight::Solid;
    CHECK(lares::key_change_plan(base, want, k, c));
    CHECK(lares::key_change_empty(c));

    // A kept effect goes to the profile and takes the lights back from software.
    want = base;
    want.light = lares::KeyLight::Ripple;
    want.rgb[0] = 0x00; want.rgb[1] = 0xff; want.rgb[2] = 0x00;
    CHECK(lares::key_change_plan(base, want, k, c));
    CHECK(c.light && c.release && c.lit.effect == lares::KeyLight::Ripple && c.lit.rgb[1] == 0xff);
    CHECK(c.brightness < 0 && c.dim_s < 0 && c.startup < 0);

    // From a live Solid, Built-in is a change even though the profile already says it.
    lares::KeyboardSettings live = base;
    live.light = lares::KeyLight::Solid;
    want = live;
    want.light = lares::KeyLight::Own;
    CHECK(lares::key_change_plan(live, want, k, c));
    CHECK(c.light && c.lit.effect == lares::KeyLight::Own);

    // Brightness is the device's value; timers and effects only when changed.
    want = base;
    want.brightness = 100;
    want.off_s = 600;
    want.shutdown = !base.shutdown;
    CHECK(lares::key_change_plan(base, want, k, c));
    CHECK(c.brightness == k.brightness_max && c.off_s == 600 && c.dim_s < 0 && !c.light);
    CHECK(c.shutdown == (want.shutdown ? 1 : 0) && c.startup < 0);

    // Nothing it can't hold.
    lares::HidppKeyboard bare;
    CHECK(!lares::key_change_plan(base, want, bare, c));
}

static void test_hid_find()
{
    std::vector<lares::HidCollection> all;
    auto add = [&](const wchar_t* path, uint16_t vid, uint16_t pid, uint16_t page, uint16_t usage, const wchar_t* parent) {
        lares::HidCollection c;
        c.path = path;
        c.vid = vid;
        c.pid = pid;
        c.usage_page = page;
        c.usage = usage;
        c.parent = parent;
        all.push_back(c);
    };
    add(L"\\\\?\\hid#vid_03f0&pid_0f98&mi_02#a", 0x03f0, 0x0f98, 0xff00, 1, L"USB\\VID_03F0&PID_0F98&MI_02\\x");
    add(L"\\\\?\\hid#vid_03f0&pid_0f98&mi_03#b", 0x03f0, 0x0f98, 0x0059, 1, L"USB\\VID_03F0&PID_0F98&MI_03\\x");
    add(L"\\\\?\\hid#vid_03f0&pid_0f98&mi_00#c", 0x03f0, 0x0f98, 0x0001, 2, L"USB\\VID_03F0&PID_0F98&MI_00\\x");
    add(L"\\\\?\\hid#vid_046d&pid_c547&mi_02&col01#d", 0x046d, 0xc547, 0xff00, 1, L"USB\\VID_046D&PID_C547&MI_02\\x");
    add(L"\\\\?\\hid#vid_046d&pid_c547&mi_02&col02#e", 0x046d, 0xc547, 0xff00, 2, L"USB\\VID_046D&PID_C547&MI_02\\x");
    add(L"\\\\?\\hid#hid_device_system_vhf#f", 0x046d, 0x0000, 0x0059, 1,
        L"USB\\VID_046D&PID_C547&LAMPARRAY\\1&ABCDEF&0&1_SLOT01");
    add(L"\\\\?\\hid#hid_device_system_vhf#g", 0x046d, 0x0000, 0x0059, 1,
        L"USB\\VID_046D&PID_C547&LAMPARRAY\\1&ABCDEF&0&1_SLOT00");
    auto f = lares::hid_find(all);
    CHECK(f.hyperx_receiver == L"\\\\?\\hid#vid_03f0&pid_0f98&mi_02#a");
    CHECK(f.hyperx_lamps_receiver == L"\\\\?\\hid#vid_03f0&pid_0f98&mi_03#b");
    CHECK(f.hyperx_cable.empty());
    CHECK(f.hidpp_short == L"\\\\?\\hid#vid_046d&pid_c547&mi_02&col01#d");
    CHECK(f.hidpp_long == L"\\\\?\\hid#vid_046d&pid_c547&mi_02&col02#e");
    CHECK(f.keyboard_lamps == L"\\\\?\\hid#hid_device_system_vhf#g");   // the keyboard's slot, not another's

    // The key Windows keeps a device's Dynamic Lighting under.
    CHECK(lares::lighting_key_name(L"\\\\?\\hid#vid_03f0&pid_0f98&mi_03#1&abcdef&0&0000#{4d1e55b2}") ==
          L"hid#vid_03f0&pid_0f98&mi_03#1&abcdef&0&0000#{4d1e55b2}");
    CHECK(!lares::windows_lighting_on(L""));
}

/* AirDrop's Windows end: what lares-share.exe says, the send command's
 * paths, and the Bluetooth wake-up's bytes. */
static void test_share()
{
    using namespace lares;

    ShareSession s;
    CHECK(!share_parse_block({ "name pc" }, s));   // no state line: not a block

    std::vector<std::string> idle = {
        "state setup=ready link=off receiving=0 left=0 sending=0 wake=0 quiet=0",
        "name my-pc",
        "card Wi-Fi card for testing",
    };
    CHECK(share_parse_block(idle, s));
    CHECK(s.ready && s.link == ShareLink::Off && !s.receiving && !s.sending && !s.wake && !s.quiet);
    CHECK(s.name == "my-pc" && s.card == "Wi-Fi card for testing");
    CHECK(s.idle() && !s.has_incoming && s.devices.empty());

    std::vector<std::string> busy = {
        "state setup=ready link=up receiving=1 left=540 sending=1 wake=1 quiet=1",
        "name my pc",
        "error the card left",
        "incoming id=3 state=receiving done=1024 total=4096 links=0",
        "incoming-sender Ana's iPhone",
        "incoming-name IMG 1.HEIC",
        "incoming-name IMG 2.HEIC",
        "incoming-message none",
        "device state=sending sent=5 total=10\tkey one\tAna's iPad\tiPad13,1\t",
        "device state=failed sent=0 total=0\tk2\tMac\t\tThey said no. Really.",
        "device state=found sent=0 total=0",   // no key: dropped
        "something new",                        // a line a later lares-share adds
    };
    CHECK(share_parse_block(busy, s));
    CHECK(s.link == ShareLink::Up && s.receiving && s.left == 540 && s.sending && s.wake && s.quiet);
    CHECK(s.name == "my pc" && s.error == "the card left" && !s.idle());
    CHECK(s.has_incoming && s.incoming.id == 3 && s.incoming.state == ShareIncomingState::Receiving);
    CHECK(s.incoming.done == 1024 && s.incoming.total == 4096 && !s.incoming.links);
    CHECK(s.incoming.sender == "Ana's iPhone" && s.incoming.names.size() == 2 && s.incoming.names[1] == "IMG 2.HEIC");
    CHECK(s.devices.size() == 2);
    CHECK(s.devices[0].state == ShareDeviceState::Sending && s.devices[0].sent == 5 && s.devices[0].total == 10);
    CHECK(s.devices[0].key == "key one" && s.devices[0].name == "Ana's iPad" && s.devices[0].model == "iPad13,1");
    CHECK(s.devices[0].message.empty());
    CHECK(s.devices[1].state == ShareDeviceState::Failed && s.devices[1].model.empty());
    CHECK(s.devices[1].message == "They said no. Really.");

    /* A name can't pass itself off as another line's fields. */
    CHECK(share_parse_block({ "state setup=ready link=off receiving=0 left=0 sending=0 wake=0 quiet=0",
                              "name pc link=up receiving=1" }, s));
    CHECK(s.link == ShareLink::Off && !s.receiving && s.name == "pc link=up receiving=1");
    CHECK(share_parse_block({ "state setup=needs-allow link=failed receiving=0 left=99999999999 sending=0 wake=0 quiet=0",
                              "incoming id=1 state=done done=0 total=0 links=1",
                              "incoming-name https://example.com/a",
                              "incoming-saved https://example.com/a" }, s));
    CHECK(!s.ready && s.link == ShareLink::Failed && s.left == 24 * 3600);
    CHECK(s.incoming.state == ShareIncomingState::Done && s.incoming.links && s.incoming.saved.size() == 1);
    CHECK(!s.idle());   // a card that's still shown keeps the session

    /* Paths go to lares-share.exe as they are, in UTF-8, a tab before each. */
    std::vector<std::wstring> sent_names;
    CHECK(share_send_line({ L"C:\\Users\\me\\My file.txt", L"E:\\ni\u00F1o\\\U0001F600.png" }, &sent_names) ==
          "send\tC:\\Users\\me\\My file.txt\tE:\\ni\xC3\xB1o\\\xF0\x9F\x98\x80.png");
    CHECK(sent_names.size() == 2 && sent_names[0] == L"My file.txt" && sent_names[1] == L"\U0001F600.png");
    sent_names.clear();
    CHECK(share_send_line({ L"C:\\a\tb.txt", L"\\\\server\\share\\c.txt" }, &sent_names) == "send\t\\\\server\\share\\c.txt");
    CHECK(sent_names.size() == 1 && sent_names[0] == L"c.txt");
    CHECK(share_send_line({ L"C:\\line\nbreak.txt" }, nullptr).empty());
    CHECK(share_send_line({}, nullptr).empty());

    ShareIncoming in;
    CHECK(share_offer_text(in) == "files");
    in.names = { "a.jpg" };
    CHECK(share_offer_text(in) == "a.jpg");
    in.names = { "a.jpg", "b.jpg", "c.jpg" };
    CHECK(share_offer_text(in) == "a.jpg and 2 more");
    in.links = true;
    CHECK(share_offer_text(in) == "links");
    in.names = { "https://example.com" };
    CHECK(share_offer_text(in) == "a link");

    CHECK(share_format_size(0) == "0 bytes");
    CHECK(share_format_size(999) == "999 bytes");
    CHECK(share_format_size(1000) == "1.0 kB");
    CHECK(share_format_size(5200000) == "5.2 MB");
    CHECK(share_format_size(3400000000ull) == "3.4 GB");

    CHECK(share_link_opens("https://example.com/a?b=c"));
    CHECK(share_link_opens("HTTP://example.com"));
    CHECK(!share_link_opens("https://"));
    CHECK(!share_link_opens("file:///C:/Windows/system32/calc.exe"));
    CHECK(!share_link_opens("C:\\Windows\\system32\\calc.exe"));
    CHECK(!share_link_opens("javascript:alert(1)"));
    CHECK(!share_link_opens("https://example.com/\" & calc"));
    CHECK(!share_link_opens("https://example.com/a b"));

    /* The same bytes src/airdrop/ble.c hands BlueZ, after the type and length. */
    const uint8_t tag[3] = { 0xAA, 0xBB, 0xCC };
    uint8_t wake[kAirdropWakeBytes];
    airdrop_wake_data(tag, wake);
    const uint8_t want[kAirdropWakeBytes] = { 0x05, 0x12, 0x40, 0xAA, 0xBB, 0xCC, 0, 0, 0, 0, 0x03, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    CHECK(std::memcmp(wake, want, sizeof(want)) == 0);

    /* Discoverability modes, live browsing, incoming model/thumb/contact, and direct send-to. */
    std::vector<std::string> contacts_block = {
        "state setup=ready link=up mode=contacts receiving=1 left=0 browsing=1 sending=0 wake=1 quiet=0",
        "name Studio PC",
        "incoming id=7 state=asking done=0 total=4096 links=0",
        "incoming-sender Susuin",
        "incoming-model iPhone17,1",
        "incoming-thumb C:\\Temp\\thumb.png",
        "incoming-contact " + share_sha256_hex("susuin@example.com"),
        "incoming-name photo.png",
    };
    CHECK(share_parse_block(contacts_block, s));
    CHECK(s.mode == ShareDiscoverMode::ContactsOnly && s.receiving && s.browsing && !s.idle());
    CHECK(s.has_incoming && s.incoming.sender_model == "iPhone17,1");
    CHECK(s.incoming.thumb_path == "C:\\Temp\\thumb.png");
    CHECK(s.incoming.matched_hash == share_sha256_hex("susuin@example.com"));

    std::vector<std::wstring> direct_names;
    CHECK(share_send_to_line("k1", { L"C:\\a\\photo.png" }, &direct_names) == "send-to\tk1\tC:\\a\\photo.png");
    CHECK(direct_names.size() == 1 && direct_names[0] == L"photo.png");
    CHECK(share_send_to_line("bad\tkey", { L"C:\\a\\photo.png" }, nullptr).empty());

    /* Device labels, kinds, initials, and ETA formatting. */
    CHECK(share_model_label("iPhone17,1", "Susuin") == "iPhone");
    CHECK(share_model_label("MacBookAir10,1", "Alex") == "MacBook Air");
    CHECK(share_model_label("MacBookPro18,3", "Work") == "MacBook Pro");
    CHECK(share_model_label("iPad14,5", "Maya") == "iPad");
    CHECK(share_model_label("", "Alex's MacBook Air") == "MacBook Air");
    CHECK(share_device_kind("iPhone17,1", "Susuin") == ShareDeviceKind::Phone);
    CHECK(share_device_kind("MacBookAir10,1", "Alex") == ShareDeviceKind::Laptop);
    CHECK(share_device_kind("iPad14,5", "Maya") == ShareDeviceKind::Tablet);
    CHECK(share_device_kind("iMac21,1", "Desk") == ShareDeviceKind::Desktop);
    CHECK(share_device_kind("Watch7,1", "Wrist") == ShareDeviceKind::Watch);
    CHECK(share_initials("Susuin") == "S");
    CHECK(share_initials("Alex Rivera") == "AR");
    CHECK(share_initials("Maya's iPad") == "M");
    CHECK(share_format_eta(1000, 1000, 1000) == "Less than 5 seconds");
    CHECK(share_format_eta(500, 1000, 5000) == "About 5 seconds");
    CHECK(share_format_eta(0, 1000, 5000).empty());

    /* NIST SHA-256 test vectors, contact hashing, and INI round-trip. */
    CHECK(share_sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(share_sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(share_hash_email("  Alice@Example.COM ") == share_sha256_hex("alice@example.com"));
    auto ph = share_hash_phone_variants("+1 (555) 123-4567");
    CHECK(ph.size() == 2);
    CHECK(ph[0] == share_sha256_hex("+15551234567") && ph[1] == share_sha256_hex("15551234567"));

    std::vector<ShareContact> clist = {
        { "Susuin", "Susuin", "susuin@example.com", "+1 555-0100", "C:\\Pics\\cat.png" },
    };
    std::string cini = serialize_contacts_ini(clist);
    auto cback = parse_contacts_ini("\xEF\xBB\xBF" + cini);
    CHECK(cback.size() == 1 && cback[0].name == "Susuin" && cback[0].email == "susuin@example.com" &&
          cback[0].phone == "+1 555-0100" && cback[0].photo == "C:\\Pics\\cat.png");
    CHECK(share_contact_hashes(cback).size() == 3);
    CHECK(share_find_contact(cback, "Unknown", share_sha256_hex("susuin@example.com")) != nullptr);
    CHECK(share_find_contact(cback, "Unknown", share_sha256_hex("+15550100")) != nullptr);
    CHECK(share_find_contact(cback, "susuin") != nullptr);
    CHECK(share_find_contact(cback, "Nobody") == nullptr);

    /* Contact without email or phone yields no Contacts Only hashes until edited. */
    std::vector<ShareContact> dev_only = { { "Alex", "Alex's iPhone", "", "", "" } };
    CHECK(share_contact_hashes(dev_only).empty());
    dev_only[0].email = "Alex@Example.com";
    dev_only[0].phone = "+1 (555) 010-9999";
    auto edited = parse_contacts_ini(serialize_contacts_ini(dev_only));
    CHECK(edited.size() == 1 && edited[0].email == "Alex@Example.com" && edited[0].phone == "+1 (555) 010-9999");
    auto edited_hashes = share_contact_hashes(edited);
    CHECK(edited_hashes.size() == 3);
    CHECK(share_find_contact(edited, "Unknown", share_sha256_hex("alex@example.com")) != nullptr);
    CHECK(share_find_contact(edited, "Unknown", share_sha256_hex("15550109999")) != nullptr);

    /* iOS curly apostrophe (U+2019) and possessive owner-prefix matching. */
    std::vector<ShareContact> apost = {
        { "Alex", "Alex's iPhone", "alex@example.com", "", "C:\\Pics\\alex.png" },
        { "Maya", "", "", "", "C:\\Pics\\maya.png" },
    };
    const ShareContact* hit_alex = share_find_contact(apost, "Alex\xE2\x80\x99s iPhone");
    CHECK(hit_alex != nullptr && hit_alex->name == "Alex");
    const ShareContact* hit_maya = share_find_contact(apost, "Maya\xE2\x80\x99s iPad");
    CHECK(hit_maya != nullptr && hit_maya->name == "Maya");
    const ShareContact* hit_alex_mac = share_find_contact(apost, "Alex\xE2\x80\x99s MacBook Air");
    CHECK(hit_alex_mac != nullptr && hit_alex_mac->name == "Alex");

    /* Issue #117: media format state field, mixed Files+Items incoming-link, and URL send lines. */
    std::vector<std::string> mixed_block = {
        "state setup=ready link=up mode=everyone media=original receiving=1 left=420 browsing=1 sending=0 wake=1 quiet=0",
        "name Studio PC",
        "incoming id=9 state=done done=2048 total=2048 links=0",
        "incoming-sender Susuin",
        "incoming-name photo.heic",
        "incoming-link https://example.com/album",
        "incoming-saved C:\\Users\\me\\Downloads\\photo.heic",
    };
    CHECK(share_parse_block(mixed_block, s));
    CHECK(s.original_media == true);
    CHECK(s.has_incoming && !s.incoming.links);
    CHECK(s.incoming.names.size() == 1 && s.incoming.names[0] == "photo.heic");
    CHECK(s.incoming.offered_links.size() == 1 && s.incoming.offered_links[0] == "https://example.com/album");
    CHECK(share_offer_text(s.incoming) == "photo.heic and 1 link");
    s.incoming.names.push_back("clip.mov");
    CHECK(share_offer_text(s.incoming) == "photo.heic and 2 more");

    std::vector<std::string> ok_urls;
    CHECK(share_send_url_line({ "https://example.com/a", "javascript:alert(1)", "http://example.org/b" }, &ok_urls) ==
          "send-url\thttps://example.com/a\thttp://example.org/b");
    CHECK(ok_urls.size() == 2);
    ok_urls.clear();
    CHECK(share_send_url_to_line("k1", { "https://example.com/x" }, &ok_urls) == "send-url-to\tk1\thttps://example.com/x");
    CHECK(ok_urls.size() == 1 && ok_urls[0] == "https://example.com/x");
    CHECK(share_send_url_to_line("bad\tkey", { "https://example.com/x" }).empty());
    CHECK(share_send_url_line({ "file:///C:/Windows/win.ini", "https://example.com/a b" }).empty());
}

// The shell's settings (issue #141): everything off when nothing is saved,
// a round trip, pins, and what a broken file does.
static bool key_exists(const wchar_t* path)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    RegCloseKey(k);
    return true;
}

static DWORD subkey_count(const wchar_t* path)
{
    HKEY k;
    DWORD n = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_READ, &k) != ERROR_SUCCESS) return 0;
    RegQueryInfoKeyW(k, nullptr, nullptr, nullptr, &n, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    RegCloseKey(k);
    return n;
}

// Whether Windows lists the program at `exe` among the handlers for `ext`.
static bool windows_lists_handler(const wchar_t* ext, const std::wstring& exe)
{
    IEnumAssocHandlers* list = nullptr;
    bool found = false;
    if (FAILED(SHAssocEnumHandlers(ext, ASSOC_FILTER_NONE, &list)) || !list) return false;
    IAssocHandler* h = nullptr;
    ULONG got = 0;
    while (!found && list->Next(1, &h, &got) == S_OK && got == 1) {
        LPWSTR name = nullptr;
        if (SUCCEEDED(h->GetName(&name)) && name) {
            /* The program's path, as Windows reads it from the open command. */
            std::wstring path(name);
            CoTaskMemFree(name);
            for (wchar_t& ch : path) ch = static_cast<wchar_t>(towlower(ch));
            std::wstring want(exe);
            for (wchar_t& ch : want) ch = static_cast<wchar_t>(towlower(ch));
            found = path == want || path.find(L"lares-view.exe") != std::wstring::npos;
        }
        h->Release();
    }
    list->Release();
    return found;
}

// Lares offered for Markdown and pictures (issue #159): on a test key and a
// journal of the test's own, never the PC's file types; with
// LARES_TEST_REAL_FILETYPES=1 (GitHub's runner only), for real, checked
// through Windows' own list of handlers.
static void test_file_types()
{
    using namespace lares;
    const std::wstring root = L"HKCU\\Software\\Lares\\UnitFileTypes";
    std::vector<FileTypeChange> changes = filetypes_changes(root, L"X:\\made-up\\lares-view.exe");
    CHECK(!changes.empty());
    bool user_choice = false, outside = false;
    for (const FileTypeChange& c : changes) {
        if (c.target.find(L"UserChoice") != std::wstring::npos) user_choice = true;
        if (c.target.compare(0, root.size(), root) != 0) outside = true;
    }
    CHECK(!user_choice);
    CHECK(!outside);
    CHECK(changes.front().key); // a key is made before anything goes in it

    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring journal = std::wstring(tmp) + L"lares-unit-filetypes.log";
    DeleteFileW(journal.c_str());
    std::string said;
    CHECK(!filetypes_offered(root));
    CHECK(filetypes_offer(journal.c_str(), root, L"X:\\made-up\\lares-view.exe", said));
    CHECK(filetypes_offered(root));
    CHECK(key_exists(L"Software\\Lares\\UnitFileTypes\\Software\\Classes\\.md\\OpenWithProgids"));
    CHECK(key_exists(L"Software\\Lares\\UnitFileTypes\\Software\\Lares\\Capabilities\\FileAssociations"));
    CHECK(filetypes_withdraw(journal.c_str(), said));
    CHECK(!filetypes_offered(root));
    // Every key the offer made is gone: nothing left under Classes, and the
    // keys that were not there before are not there now.
    CHECK(subkey_count(L"Software\\Lares\\UnitFileTypes\\Software\\Classes") == 0);
    CHECK(!key_exists(L"Software\\Lares\\UnitFileTypes\\Software\\Lares"));
    CHECK(!key_exists(L"Software\\Lares\\UnitFileTypes\\Software\\RegisteredApplications"));
    CHECK(GetFileAttributesW(journal.c_str()) == INVALID_FILE_ATTRIBUTES); // nothing owed: the journal is gone
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Lares\\UnitFileTypes");
    remove_empty_lares_key();

    wchar_t real[4] = L"";
    if (GetEnvironmentVariableW(L"LARES_TEST_REAL_FILETYPES", real, 4) != 1 || real[0] != L'1') return;
    wchar_t self[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring view(self, n);
    view = view.substr(0, view.find_last_of(L'\\')) + L"\\lares-view.exe";
    CHECK(GetFileAttributesW(view.c_str()) != INVALID_FILE_ATTRIBUTES);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::wstring jreal = std::wstring(tmp) + L"lares-unit-filetypes-real.log";
    DeleteFileW(jreal.c_str());
    CHECK(!windows_lists_handler(L".md", view));
    CHECK(filetypes_offer(jreal.c_str(), L"HKCU", view, said));
    CHECK(windows_lists_handler(L".md", view));
    CHECK(windows_lists_handler(L".png", view));
    CHECK(filetypes_withdraw(jreal.c_str(), said));
    CHECK(!windows_lists_handler(L".md", view));
    CHECK(!windows_lists_handler(L".png", view));
    CHECK(!key_exists(L"Software\\Classes\\Lares.Markdown"));
    CHECK(!key_exists(L"Software\\Classes\\Lares.Image"));
    CoUninitialize();
    std::printf("file types offered and withdrawn for real: Windows listed lares-view.exe for .md and .png, then not\n");
}

static void test_shell_prefs()
{
    lares::ShellPrefs def = lares::parse_shell_ini("");
    CHECK(!def.any_part());
    CHECK(!def.bar && !def.dock && !def.launcher && !def.launcher_windows_key && !def.files && !def.viewers);
    CHECK(def.dock_hide == lares::DockHide::WhenCovered);
    CHECK(def.animations && def.dock_window_counts && def.dock_media);
    CHECK(!def.pins_saved && def.pins.empty());
    CHECK(lares::serialize_shell_ini(def).find("dock-pin") == std::string::npos);
    // Unknown groups and keys, and nonsense values, change nothing.
    lares::ShellPrefs junk = lares::parse_shell_ini("[parts]\ntop-bar=maybe\nnothing=true\n[other]\ndock=true\n");
    CHECK(!junk.any_part());

    lares::ShellPrefs p;
    p.bar = true;
    p.dock = true;
    p.files = true;
    p.bar_auto_hide = true;
    p.week_starts_monday = true;
    p.bar_airdrop = true;
    p.bar_indicators = true;
    // The clock (issue #165): 24-hour, day and date by default; a picture
    // of the user's own with quotes and a colon survives the file.
    {
        lares::ShellPrefs fresh;
        CHECK(fresh.clock_24h && !fresh.clock_seconds && fresh.clock_weekday && fresh.clock_date);
        CHECK(fresh.clock_date_style == 0 && fresh.clock_format.empty());
    }
    p.clock_24h = false;
    p.clock_seconds = true;
    p.clock_weekday = false;
    p.clock_date_style = 4;
    p.clock_format = "'week' dddd, h:mm:ss tt";
    p.dock_hide = lares::DockHide::AlwaysShown;
    p.dock_media = false;
    p.animations = false;
    p.pins_saved = true;
    p.pins.push_back({ "Terminal", "Microsoft.WindowsTerminal_8wekyb3d8bbwe!App", "", "", "" });
    p.pins.push_back({ "Editor", "", "C:\\Program Files\\Editor\\editor.exe", "--new-window", "editor.png" });
    p.pins.push_back({ "Nothing", "", "", "", "" }); // names nothing to start: dropped
    lares::ShellPrefs back = lares::parse_shell_ini(lares::serialize_shell_ini(p));
    CHECK(back.bar && back.dock && back.files && !back.launcher && !back.viewers);
    CHECK(back.bar_auto_hide && back.week_starts_monday && back.bar_airdrop && back.bar_indicators);
    CHECK(!back.clock_24h && back.clock_seconds && !back.clock_weekday && back.clock_date);
    CHECK(back.clock_date_style == 4 && back.clock_format == "'week' dddd, h:mm:ss tt");
    CHECK(lares::parse_shell_ini("[clock]\ndate-style=9\n").clock_date_style == 0); // out of range: the first style
    CHECK(back.dock_hide == lares::DockHide::AlwaysShown);
    CHECK(!back.dock_media && !back.animations);
    CHECK(back.pins_saved && back.pins.size() == 2);
    CHECK(back.pins.size() == 2 && back.pins[0].app_id == "Microsoft.WindowsTerminal_8wekyb3d8bbwe!App");
    CHECK(back.pins.size() == 2 && back.pins[1].path == "C:\\Program Files\\Editor\\editor.exe" &&
          back.pins[1].args == "--new-window" && back.pins[1].icon == "editor.png");
    CHECK(lares::parse_shell_ini("[dock]\nhide=auto-hide\n").dock_hide == lares::DockHide::AutoHide);

    // Files' bookmarks round-trip; one without a path is dropped.
    lares::ShellPrefs marks;
    marks.bookmarks.push_back({ "Projects", "D:\\Projects" });
    marks.bookmarks.push_back({ "Nothing", "" });
    marks.bookmarks.push_back({ "Photos", "E:\\Photos\\2026" });
    lares::ShellPrefs marks_back = lares::parse_shell_ini(lares::serialize_shell_ini(marks));
    CHECK(marks_back.bookmarks.size() == 2);
    CHECK(marks_back.bookmarks.size() == 2 && marks_back.bookmarks[1].path == "E:\\Photos\\2026" &&
          marks_back.bookmarks[1].name == "Photos");
    CHECK(!marks_back.pins_saved); // bookmarks are not dock pins

    // An emptied dock stays empty instead of getting the first set back.
    lares::ShellPrefs empty;
    empty.pins_saved = true;
    lares::ShellPrefs empty_back = lares::parse_shell_ini(lares::serialize_shell_ini(empty));
    CHECK(empty_back.pins_saved && empty_back.pins.empty());

    // A value with a line break cannot start a key of its own.
    lares::ShellPrefs sneaky;
    sneaky.pins_saved = true;
    sneaky.pins.push_back({ "A\n[parts]\ntop-bar=true", "", "C:\\a.exe", "", "" });
    lares::ShellPrefs sneaky_back = lares::parse_shell_ini(lares::serialize_shell_ini(sneaky));
    CHECK(!sneaky_back.bar && sneaky_back.pins.size() == 1);

    // The C side, on a file of its own through the dry run.
    wchar_t old_dry[16] = L"";
    DWORD had_dry = GetEnvironmentVariableW(L"LARES_DRY_RUN", old_dry, 16);
    SetEnvironmentVariableW(L"LARES_DRY_RUN", L"1");
    wchar_t file[MAX_PATH];
    CHECK(lares_shell_dry_run());
    CHECK(lares_shell_settings_file(file, MAX_PATH) && wcsstr(file, L"shell-dry.ini") != nullptr);
    std::wstring backup = std::wstring(file) + L".unit-backup";
    bool had_file = MoveFileExW(file, backup.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    LaresShellPrefs c = {};
    lares_shell_prefs_load(&c);
    CHECK(!c.bar && !c.dock && c.animations && c.dock_hide == LARES_DOCK_WHEN_COVERED);
    CHECK(lares_shell_pins_load(nullptr, 0) == -1);
    LaresDockPin pin = {};
    wcscpy_s(pin.name, L"Notes");
    wcscpy_s(pin.path, L"C:\\Windows\\notepad.exe");
    CHECK(lares_shell_pins_save(&pin, 1));
    c.dock = true;
    c.dock_hide = LARES_DOCK_AUTO_HIDE;
    CHECK(lares_shell_prefs_save(&c));
    LaresShellPrefs c2 = {};
    lares_shell_prefs_load(&c2);
    CHECK(c2.dock && !c2.bar && c2.dock_hide == LARES_DOCK_AUTO_HIDE);
    LaresDockPin pins[4] = {};
    CHECK(lares_shell_pins_load(pins, 4) == 1 && wcscmp(pins[0].name, L"Notes") == 0); // kept by the prefs save
    LaresBookmark mark = {};
    wcscpy_s(mark.name, L"Work");
    wcscpy_s(mark.path, L"D:\\Work");
    CHECK(lares_shell_bookmarks_save(&mark, 1));
    LaresBookmark marks_c[4] = {};
    CHECK(lares_shell_bookmarks_load(marks_c, 4) == 1 && wcscmp(marks_c[0].path, L"D:\\Work") == 0);
    CHECK(lares_shell_pins_load(pins, 4) == 1); // the pins stay beside the bookmarks
    DeleteFileW(file);
    if (had_file) MoveFileExW(backup.c_str(), file, MOVEFILE_REPLACE_EXISTING);
    SetEnvironmentVariableW(L"LARES_DRY_RUN", had_dry ? old_dry : nullptr);
}

// Programs found the way Windows finds them (issue #141).
static void test_programs()
{
    wchar_t folder[MAX_PATH];
    CHECK(lares_service_program_folder(L"\"C:\\Program Files\\Tailscale\\tailscaled.exe\"", folder, MAX_PATH) &&
          wcscmp(folder, L"C:\\Program Files\\Tailscale") == 0);
    CHECK(lares_service_program_folder(L"\"D:\\Apps\\Sunshine\\tools\\sunshinesvc.exe\" --flag", folder, MAX_PATH) &&
          wcscmp(folder, L"D:\\Apps\\Sunshine\\tools") == 0);
    CHECK(lares_service_program_folder(L"  C:\\Program Files\\Some App\\svc.exe -k run", folder, MAX_PATH) &&
          wcscmp(folder, L"C:\\Program Files\\Some App") == 0);
    CHECK(lares_service_program_folder(L"\\??\\E:\\x\\y.exe", folder, MAX_PATH) && wcscmp(folder, L"E:\\x") == 0);
    CHECK(lares_service_program_folder(L"%SystemRoot%\\System32\\svchost.exe -k netsvcs", folder, MAX_PATH) &&
          wcschr(folder, L'%') == nullptr);
    CHECK(!lares_service_program_folder(L"\"unterminated", folder, MAX_PATH));
    CHECK(!lares_service_program_folder(L"svc.exe", folder, MAX_PATH));
    wchar_t tiny[4];
    CHECK(!lares_service_program_folder(L"\"C:\\Program Files\\T\\t.exe\"", tiny, 4));

    wchar_t path[MAX_PATH], name[64];
    CHECK(lares_windows_program(L"explorer.exe", path, MAX_PATH) && wcsstr(path, L"\\explorer.exe") != nullptr);
    CHECK(lares_windows_program(L"cmd.exe", path, MAX_PATH));
    CHECK(!lares_windows_program(L"no-such-program-here.exe", path, MAX_PATH));
    // Every Windows has at least the command prompt.
    CHECK(lares_find_terminal(path, MAX_PATH, name, 64) && name[0] != 0);
    // Tailscale and a browser may be missing; when found, the file exists.
    if (lares_find_tailscale(path, MAX_PATH)) CHECK(GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES);
    if (lares_find_browser(path, MAX_PATH, name, 64)) CHECK(GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES && name[0]);
}

int main()
{
    test_share();
    test_livelight_steps();
    test_key_change_plan();
    test_hid_find();
    test_cli();
    test_pad_autostart();
    test_crash_names();
    test_theme();
    test_config();
    test_shared_art();
    test_hw_helpers();
    test_remote_helpers();
    test_hyperx_and_hidpp();
    test_pad_map_and_controller();
    test_helper();
    test_hidpp_allowed_matrix();
    test_config_escaping_and_pad_shutdown();
    test_shell_prefs();
    test_programs();
    test_file_types();
    if (failures == 0) {
        std::printf("lares-win-unit: all passed\n");
        return 0;
    }
    std::fprintf(stderr, "lares-win-unit: %d failure(s)\n", failures);
    return 1;
}
