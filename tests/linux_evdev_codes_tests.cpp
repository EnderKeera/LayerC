// One expected list for the physical codes that profiles store, checked against
// the evdev tables and, where X11 is built, against the X11 tables too. A profile
// must fire on the same key whichever source reads it.
#include "evdev_codes.hpp"
#include "test_support.hpp"
#ifdef LAYERC_TEST_X11_CODES
#include "x11_input.hpp"
#endif

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>

namespace {
using layerc::test::expect;
using namespace layerc::platform;

// The names are those xkeyboard-config's evdev keycodes give the Linux key,
// alias included (MENU is an alias of the KEY_COMPOSE position).
struct ExpectedKey {
  std::uint16_t key;
  std::string_view xkb_name;
  std::uint16_t scan_code;
};
constexpr ExpectedKey expected_keys[] = {
    {KEY_ESC, "ESC", 0x01},         {KEY_1, "AE01", 0x02},           {KEY_2, "AE02", 0x03},
    {KEY_3, "AE03", 0x04},          {KEY_4, "AE04", 0x05},           {KEY_5, "AE05", 0x06},
    {KEY_6, "AE06", 0x07},          {KEY_7, "AE07", 0x08},           {KEY_8, "AE08", 0x09},
    {KEY_9, "AE09", 0x0A},          {KEY_0, "AE10", 0x0B},           {KEY_MINUS, "AE11", 0x0C},
    {KEY_EQUAL, "AE12", 0x0D},      {KEY_BACKSPACE, "BKSP", 0x0E},   {KEY_TAB, "TAB", 0x0F},
    {KEY_Q, "AD01", 0x10},          {KEY_W, "AD02", 0x11},           {KEY_E, "AD03", 0x12},
    {KEY_R, "AD04", 0x13},          {KEY_T, "AD05", 0x14},           {KEY_Y, "AD06", 0x15},
    {KEY_U, "AD07", 0x16},          {KEY_I, "AD08", 0x17},           {KEY_O, "AD09", 0x18},
    {KEY_P, "AD10", 0x19},          {KEY_LEFTBRACE, "AD11", 0x1A},   {KEY_RIGHTBRACE, "AD12", 0x1B},
    {KEY_ENTER, "RTRN", 0x1C},      {KEY_LEFTCTRL, "LCTL", 0x1D},    {KEY_A, "AC01", 0x1E},
    {KEY_S, "AC02", 0x1F},          {KEY_D, "AC03", 0x20},           {KEY_F, "AC04", 0x21},
    {KEY_G, "AC05", 0x22},          {KEY_H, "AC06", 0x23},           {KEY_J, "AC07", 0x24},
    {KEY_K, "AC08", 0x25},          {KEY_L, "AC09", 0x26},           {KEY_SEMICOLON, "AC10", 0x27},
    {KEY_APOSTROPHE, "AC11", 0x28}, {KEY_GRAVE, "TLDE", 0x29},       {KEY_LEFTSHIFT, "LFSH", 0x2A},
    {KEY_BACKSLASH, "BKSL", 0x2B},  {KEY_Z, "AB01", 0x2C},           {KEY_X, "AB02", 0x2D},
    {KEY_C, "AB03", 0x2E},          {KEY_V, "AB04", 0x2F},           {KEY_B, "AB05", 0x30},
    {KEY_N, "AB06", 0x31},          {KEY_M, "AB07", 0x32},           {KEY_COMMA, "AB08", 0x33},
    {KEY_DOT, "AB09", 0x34},        {KEY_SLASH, "AB10", 0x35},       {KEY_RIGHTSHIFT, "RTSH", 0x36},
    {KEY_KPASTERISK, "KPMU", 0x37}, {KEY_LEFTALT, "LALT", 0x38},     {KEY_SPACE, "SPCE", 0x39},
    {KEY_CAPSLOCK, "CAPS", 0x3A},   {KEY_F1, "FK01", 0x3B},          {KEY_F2, "FK02", 0x3C},
    {KEY_F3, "FK03", 0x3D},         {KEY_F4, "FK04", 0x3E},          {KEY_F5, "FK05", 0x3F},
    {KEY_F6, "FK06", 0x40},         {KEY_F7, "FK07", 0x41},          {KEY_F8, "FK08", 0x42},
    {KEY_F9, "FK09", 0x43},         {KEY_F10, "FK10", 0x44},         {KEY_NUMLOCK, "NMLK", 0x45},
    {KEY_PAUSE, "PAUS", 0x45},      {KEY_SCROLLLOCK, "SCLK", 0x46},  {KEY_KP7, "KP7", 0x47},
    {KEY_KP8, "KP8", 0x48},         {KEY_KP9, "KP9", 0x49},          {KEY_KPMINUS, "KPSU", 0x4A},
    {KEY_KP4, "KP4", 0x4B},         {KEY_KP5, "KP5", 0x4C},          {KEY_KP6, "KP6", 0x4D},
    {KEY_KPPLUS, "KPAD", 0x4E},     {KEY_KP1, "KP1", 0x4F},          {KEY_KP2, "KP2", 0x50},
    {KEY_KP3, "KP3", 0x51},         {KEY_KP0, "KP0", 0x52},          {KEY_KPDOT, "KPDL", 0x53},
    {KEY_102ND, "LSGT", 0x56},      {KEY_F11, "FK11", 0x57},         {KEY_F12, "FK12", 0x58},
    {KEY_F13, "FK13", 0x64},        {KEY_F14, "FK14", 0x65},         {KEY_F15, "FK15", 0x66},
    {KEY_F16, "FK16", 0x67},        {KEY_F17, "FK17", 0x68},         {KEY_F18, "FK18", 0x69},
    {KEY_F19, "FK19", 0x6A},        {KEY_F20, "FK20", 0x6B},         {KEY_F21, "FK21", 0x6C},
    {KEY_F22, "FK22", 0x6D},        {KEY_F23, "FK23", 0x6E},         {KEY_F24, "FK24", 0x76},
    {KEY_KPENTER, "KPEN", 0xE01C},  {KEY_RIGHTCTRL, "RCTL", 0xE01D}, {KEY_KPSLASH, "KPDV", 0xE035},
    {KEY_SYSRQ, "PRSC", 0xE037},    {KEY_RIGHTALT, "RALT", 0xE038},  {KEY_HOME, "HOME", 0xE047},
    {KEY_UP, "UP", 0xE048},         {KEY_PAGEUP, "PGUP", 0xE049},    {KEY_LEFT, "LEFT", 0xE04B},
    {KEY_RIGHT, "RGHT", 0xE04D},    {KEY_END, "END", 0xE04F},        {KEY_DOWN, "DOWN", 0xE050},
    {KEY_PAGEDOWN, "PGDN", 0xE051}, {KEY_INSERT, "INS", 0xE052},     {KEY_DELETE, "DELE", 0xE053},
    {KEY_LEFTMETA, "LWIN", 0xE05B}, {KEY_RIGHTMETA, "RWIN", 0xE05C}, {KEY_COMPOSE, "MENU", 0xE05D},
};

void keys_match_x11_and_the_profile_format() {
  for (const auto &expected : expected_keys) {
    const std::string name{expected.xkb_name};
    expect(evdev_key_to_scan_code(expected.key) == expected.scan_code,
           "evdev gives the physical scan code of " + name);
#ifdef LAYERC_TEST_X11_CODES
    expect(xkb_key_name_to_scan_code(expected.xkb_name) == expected.scan_code,
           "X11 gives the same scan code for " + name);
#endif
  }
  for (std::uint32_t key = 0; key <= 0xFFFFU; ++key) {
    if (std::ranges::find(expected_keys, key, &ExpectedKey::key) != std::end(expected_keys))
      continue;
    if (evdev_key_to_scan_code(static_cast<std::uint16_t>(key)))
      expect(false, "key " + std::to_string(key) + " is unmapped on X11 and must stay so");
  }
}

void mouse_buttons_match_x11_and_the_profile_format() {
  // The X server numbers these buttons 1, 3, 2, 8 and 9.
  struct ExpectedButton {
    std::uint16_t button;
    std::uint32_t x11_button;
    std::uint16_t code;
  };
  constexpr ExpectedButton expected_buttons[] = {
      {BTN_LEFT, 1, 1}, {BTN_RIGHT, 3, 2}, {BTN_MIDDLE, 2, 3}, {BTN_SIDE, 8, 4}, {BTN_EXTRA, 9, 5},
  };
  for (const auto &expected : expected_buttons) {
    expect(evdev_button_to_mouse_code(expected.button) == expected.code,
           "evdev gives profile mouse code " + std::to_string(expected.code));
#ifdef LAYERC_TEST_X11_CODES
    expect(button_to_mouse_code(expected.x11_button) == expected.code,
           "X11 gives the same mouse code " + std::to_string(expected.code));
#endif
  }
  expect(!evdev_button_to_mouse_code(BTN_TASK) && !evdev_button_to_mouse_code(BTN_TOUCH),
         "other buttons have no mouse code");
}
} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(keys_match_x11_and_the_profile_format),
                 LAYERC_TEST_CASE(mouse_buttons_match_x11_and_the_profile_format))
