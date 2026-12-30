//
// TouchControlsTests.c
// Unit tests for TouchControls.c and TouchArt.c: direct-touch device filtering,
// activation/hiding rules, Menu vs Gameplay layouts across aspect ratios and
// safe areas, stick / D-pad to movement mapping, same-frame taps, ghost-finger
// pruning, and sanity checks on the procedural button atlas.
//

#include "touch_controls.h"
#include "touch_art.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
      exit(1);                                                                 \
    }                                                                          \
  } while (0)

static const TouchButtonSpec *FindButton(const TouchLayout *layout,
                                         TouchControlId ctrl) {
  for (int i = 0; i < layout->numButtons; i++) {
    if (layout->buttons[i].control == ctrl)
      return &layout->buttons[i];
  }
  return NULL;
}

static float NormX(const TouchLayout *layout, float lx) {
  return lx / layout->logicalWidth + 0.5f;
}

static float NormY(const TouchLayout *layout, float ly) {
  return ly / layout->logicalHeight + 0.5f;
}

static TouchConfig DefaultConfig(void) {
  TouchConfig cfg = {
      .overlayMode = kTouchOverlayMode_Auto,
      .moveLayout = kTouchMoveLayout_FixedStick,
      .opacity = kTouchOpacity_Medium,
      .scale = kTouchScale_Medium,
  };
  return cfg;
}

static void TestDeviceFiltering(void) {
  // Authentic direct touchscreens are allowed (including Wayland wl_touch and
  // 2-in-1 Wacom combo finger digitizers such as ThinkPad X1 Yoga).
  CHECK(TouchControls_IsDirectTouchDeviceAllowed(1, SDL_TOUCH_DEVICE_DIRECT, ""));
  CHECK(TouchControls_IsDirectTouchDeviceAllowed(2, SDL_TOUCH_DEVICE_DIRECT, NULL));
  CHECK(TouchControls_IsDirectTouchDeviceAllowed(
      3, SDL_TOUCH_DEVICE_DIRECT, "ELAN Touchscreen"));
  CHECK(TouchControls_IsDirectTouchDeviceAllowed(
      4, SDL_TOUCH_DEVICE_DIRECT, "Goodix Capacitive TouchScreen"));
  CHECK(TouchControls_IsDirectTouchDeviceAllowed(
      40, SDL_TOUCH_DEVICE_DIRECT, "Virtual core touch (seat0)"));
  CHECK(TouchControls_IsDirectTouchDeviceAllowed(
      41, SDL_TOUCH_DEVICE_DIRECT, "xwayland-touch:10"));
  CHECK(TouchControls_IsDirectTouchDeviceAllowed(
      42, SDL_TOUCH_DEVICE_DIRECT, "Wacom HID 5266 Finger"));
  CHECK(TouchControls_IsDirectTouchDeviceAllowed(
      43, SDL_TOUCH_DEVICE_DIRECT, "Wacom Pen and multitouch sensor Finger"));
  CHECK(TouchControls_IsDirectTouchDeviceAllowed(
      44, SDL_TOUCH_DEVICE_DIRECT, "touch"));
  CHECK(TouchControls_IsDirectTouchDeviceAllowed(
      45, SDL_TOUCH_DEVICE_DIRECT, "eGalax Inc. USB TouchController"));
  CHECK(TouchControls_IsDirectTouchDeviceAllowed(
      46, SDL_TOUCH_DEVICE_DIRECT, "SiS HID Touch Controller"));
  CHECK(TouchControls_IsDirectTouchDeviceAllowed(
      47, SDL_TOUCH_DEVICE_DIRECT, "Atmel maXTouch Controller"));

  // Invalid / mouse / pen synthetic touch IDs rejected
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(0, SDL_TOUCH_DEVICE_DIRECT, ""));
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      SDL_MOUSE_TOUCHID, SDL_TOUCH_DEVICE_DIRECT, "mouse_input"));
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      SDL_PEN_TOUCHID, SDL_TOUCH_DEVICE_DIRECT, "pen_input"));

  // Indirect surfaces rejected (MacBook/laptop/Chromebook/iPad trackpads, controller pads)
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      5, SDL_TOUCH_DEVICE_INDIRECT_ABSOLUTE, ""));
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      6, SDL_TOUCH_DEVICE_INDIRECT_RELATIVE, ""));
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      7, SDL_TOUCH_DEVICE_INVALID, ""));

  // External controller / trackpad / pen names rejected even if misreported as DIRECT
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      10, SDL_TOUCH_DEVICE_DIRECT, "Valve Steam Controller"));
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      11, SDL_TOUCH_DEVICE_DIRECT, "Sony Interactive Entertainment DualSense Touchpad"));
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      12, SDL_TOUCH_DEVICE_DIRECT, "PlayStation DualShock 4 Touchpad"));
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      13, SDL_TOUCH_DEVICE_DIRECT, "ELAN1200 Chromebook Touchpad"));
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      14, SDL_TOUCH_DEVICE_DIRECT, "Apple Internal Keyboard / Trackpad"));
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      15, SDL_TOUCH_DEVICE_DIRECT, "Wacom Intuos Pen"));
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      16, SDL_TOUCH_DEVICE_DIRECT, "HID Stylus"));
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      17, SDL_TOUCH_DEVICE_DIRECT, "pen"));
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      18, SDL_TOUCH_DEVICE_DIRECT, "Wacom HID 5266 Pen"));
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      19, SDL_TOUCH_DEVICE_DIRECT, "Wacom Pen and multitouch sensor Pen"));
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      20, SDL_TOUCH_DEVICE_DIRECT, "Sony Wireless Controller"));
  CHECK(!TouchControls_IsDirectTouchDeviceAllowed(
      21, SDL_TOUCH_DEVICE_DIRECT, "Nintendo Switch Pro Controller"));
}


static void TestActivationAndHiding(void) {
  TouchControllerState state;
  TouchControls_Reset(&state);
  TouchConfig cfg = DefaultConfig();
  TouchSafeInsets insets = {0, 0, 0, 0};
  TouchLayout layout;
  TouchControls_ComputeLayout(854.0f, 480.0f, &insets, kTouchContext_Menu, &cfg,
                              &layout);

  // Hidden on boot
  CHECK(!state.visible);
  CHECK(!TouchControls_ConsumeFreshTap(&state));

  // Motion alone MUST NOT activate the overlay
  TouchControls_HandleFingerMotion(&state, &layout, 1, SDL_TOUCH_DEVICE_DIRECT,
                                   "", 100, 0.5f, 0.5f);
  CHECK(!state.visible);

  // Indirect trackpads and controller touchpads MUST NOT activate the overlay
  CHECK(!TouchControls_HandleFingerDown(&state, &cfg, &layout, 2,
                                        SDL_TOUCH_DEVICE_INDIRECT_RELATIVE, "",
                                        101, 0.5f, 0.5f));
  CHECK(!state.visible);
  CHECK(!TouchControls_HandleFingerDown(&state, &cfg, &layout, 3,
                                        SDL_TOUCH_DEVICE_DIRECT,
                                        "Steam Controller", 102, 0.5f, 0.5f));
  CHECK(!state.visible);

  // A genuine touchscreen press reveals the overlay and registers a fresh tap
  CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, 1,
                                       SDL_TOUCH_DEVICE_DIRECT, "", 200, 0.5f,
                                       0.5f));
  CHECK(state.visible);
  CHECK(TouchControls_ConsumeFreshTap(&state));
  CHECK(!TouchControls_ConsumeFreshTap(&state));
  TouchControls_HandleFingerUp(&state, 1, 200);

  // Mouse jitter keeps the overlay; deliberate mouse movement hides it
  TouchControls_HandleMouseMotion(&state, 2.0f, 1.0f);
  CHECK(state.visible);
  TouchControls_HandleMouseMotion(&state, 12.0f, 0.0f);
  CHECK(!state.visible);

  // Keyboard / gamepad input hides it too
  CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, 1,
                                       SDL_TOUCH_DEVICE_DIRECT, "", 201, 0.5f,
                                       0.5f));
  TouchControls_HandleFingerUp(&state, 1, 201);
  CHECK(state.visible);
  TouchControls_HandleOtherDeviceInput(&state);
  CHECK(!state.visible);

  // The revealing touch is show-only: tapping straight onto OK while the
  // overlay is hidden must not press OK (nor Back after sliding onto it).
  const TouchButtonSpec *okBtn = FindButton(&layout, kTouchControl_MenuConfirm);
  const TouchButtonSpec *backBtn = FindButton(&layout, kTouchControl_MenuBack);
  CHECK(okBtn != NULL && backBtn != NULL);
  float okX = NormX(&layout, okBtn->cx), okY = NormY(&layout, okBtn->cy);
  CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, 1,
                                       SDL_TOUCH_DEVICE_DIRECT, "", 202, okX,
                                       okY));
  TouchControls_Evaluate(&state, &cfg, &layout);
  CHECK(!state.output.uiConfirm);
  TouchControls_HandleFingerMotion(&state, &layout, 1, SDL_TOUCH_DEVICE_DIRECT,
                                   "", 202, NormX(&layout, backBtn->cx),
                                   NormY(&layout, backBtn->cy));
  TouchControls_Evaluate(&state, &cfg, &layout);
  CHECK(!state.output.uiBack);
  TouchControls_HandleFingerUp(&state, 1, 202);

  // Once visible, tapping OK works
  CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, 1,
                                       SDL_TOUCH_DEVICE_DIRECT, "", 203, okX,
                                       okY));
  TouchControls_Evaluate(&state, &cfg, &layout);
  CHECK(state.output.uiConfirm);
  TouchControls_HandleFingerUp(&state, 1, 203);

  // In gameplay, the revealing touch on Fire doesn't shoot, but a revealing
  // touch on the fixed stick moves immediately.
  TouchLayout play;
  TouchControls_ComputeLayout(854.0f, 480.0f, &insets, kTouchContext_Gameplay,
                              &cfg, &play);
  TouchControls_Hide(&state);
  const TouchButtonSpec *fire = FindButton(&play, kTouchControl_Attack);
  CHECK(fire != NULL);
  CHECK(TouchControls_HandleFingerDown(&state, &cfg, &play, 1,
                                       SDL_TOUCH_DEVICE_DIRECT, "", 204,
                                       NormX(&play, fire->cx),
                                       NormY(&play, fire->cy)));
  TouchControls_Evaluate(&state, &cfg, &play);
  CHECK(!state.output.attack);
  TouchControls_HandleFingerUp(&state, 1, 204);

  TouchControls_Hide(&state);
  float sx = NormX(&play, play.stick.restX), sy = NormY(&play, play.stick.restY);
  CHECK(TouchControls_HandleFingerDown(&state, &cfg, &play, 1,
                                       SDL_TOUCH_DEVICE_DIRECT, "", 205, sx, sy));
  CHECK(state.stickFingerActive);
  TouchControls_HandleFingerMotion(&state, &play, 1, SDL_TOUCH_DEVICE_DIRECT, "",
                                   205, sx, sy - 0.25f);
  TouchControls_Evaluate(&state, &cfg, &play);
  CHECK(state.output.forward);
  CHECK(!state.output.backward);
  CHECK(!state.output.turnLeft && !state.output.turnRight);
  TouchControls_HandleFingerUp(&state, 1, 205);

  // Off mode suppresses the gameplay overlay but keeps menu touches alive so a
  // touch-only device can always get back to Settings.
  TouchControls_Hide(&state);
  cfg.overlayMode = kTouchOverlayMode_Off;
  CHECK(!TouchControls_HandleFingerDown(&state, &cfg, &play, 1,
                                        SDL_TOUCH_DEVICE_DIRECT, "", 206, 0.5f,
                                        0.5f));
  CHECK(!state.visible);
  CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, 1,
                                       SDL_TOUCH_DEVICE_DIRECT, "", 207, 0.5f,
                                       0.5f));
  CHECK(state.visible);
  TouchControls_HandleFingerUp(&state, 1, 207);
  CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, 1,
                                       SDL_TOUCH_DEVICE_DIRECT, "", 208, okX,
                                       okY));
  TouchControls_Evaluate(&state, &cfg, &layout);
  CHECK(state.output.uiConfirm);
  // Entering gameplay while Off hides everything at once
  TouchControls_Evaluate(&state, &cfg, &play);
  CHECK(!state.visible);
  CHECK(!state.output.uiConfirm);
  CHECK(!state.output.attack);
}

static void CheckLayoutGeometry(const TouchLayout *layout, float winW,
                                float winH, const TouchSafeInsets *insets) {
  const float eps = 0.5f;
  float minX = -winW * 0.5f + winW * insets->left - eps;
  float maxX = winW * 0.5f - winW * insets->right + eps;
  float minY = -winH * 0.5f + winH * insets->top - eps;
  float maxY = winH * 0.5f - winH * insets->bottom + eps;

  for (int i = 0; i < layout->numButtons; i++) {
    const TouchButtonSpec *a = &layout->buttons[i];
    float r = a->diameter * 0.5f;
    CHECK(a->control > kTouchControl_None && a->control < NUM_TOUCH_CONTROLS);
    CHECK(a->glyph > kTouchGlyph_None && a->glyph < NUM_TOUCH_GLYPHS);
    CHECK(a->diameter > 20.0f);
    CHECK(a->hitRadius >= r);
    // Every button is fully visible inside the OS safe area
    CHECK(a->cx - r >= minX && a->cx + r <= maxX);
    CHECK(a->cy - r >= minY && a->cy + r <= maxY);

    // No two buttons overlap visually
    for (int j = i + 1; j < layout->numButtons; j++) {
      const TouchButtonSpec *b = &layout->buttons[j];
      CHECK(a->control != b->control);
      float dx = a->cx - b->cx, dy = a->cy - b->cy;
      float dist = sqrtf(dx * dx + dy * dy);
      CHECK(dist >= (a->diameter + b->diameter) * 0.5f - 0.01f);
    }
  }

  if (layout->stick.enabled) {
    const TouchStickSpec *st = &layout->stick;
    float r = st->ringDiameter * 0.5f;
    CHECK(st->restX - r >= minX && st->restX + r <= maxX);
    CHECK(st->restY - r >= minY && st->restY + r <= maxY);
    CHECK(st->inputTravel >= st->maxTravel);
    CHECK(st->zoneMinX < st->zoneMaxX && st->zoneMinY < st->zoneMaxY);
    // The stick never sits under a button
    for (int i = 0; i < layout->numButtons; i++) {
      const TouchButtonSpec *b = &layout->buttons[i];
      float dx = b->cx - st->restX, dy = b->cy - st->restY;
      CHECK(sqrtf(dx * dx + dy * dy) >= r + b->diameter * 0.5f);
    }
  }
}

static void TestLayoutsAcrossScreens(void) {
  const float aspects[] = {4.0f / 3.0f, 16.0f / 10.0f, 16.0f / 9.0f,
                           19.5f / 9.0f, 21.0f / 9.0f};
  const TouchSafeInsets insetSets[] = {
      {0, 0, 0, 0},
      {0.06f, 0.06f, 0.0f, 0.04f}, // notched phone in landscape
      {0.0f, 0.0f, 0.03f, 0.03f},
  };

  for (size_t a = 0; a < sizeof(aspects) / sizeof(aspects[0]); a++) {
    float h = 480.0f;
    float w = h * aspects[a];
    for (size_t in = 0; in < sizeof(insetSets) / sizeof(insetSets[0]); in++) {
      for (int scale = 0; scale < NUM_TOUCH_SCALE_LEVELS; scale++) {
        for (int move = 0; move < NUM_TOUCH_MOVE_LAYOUTS; move++) {
          TouchConfig cfg = DefaultConfig();
          cfg.scale = (uint8_t)scale;
          cfg.moveLayout = (uint8_t)move;

          TouchLayout menu, play;
          TouchControls_ComputeLayout(w, h, &insetSets[in], kTouchContext_Menu,
                                      &cfg, &menu);
          TouchControls_ComputeLayout(w, h, &insetSets[in],
                                      kTouchContext_Gameplay, &cfg, &play);

          CHECK(menu.context == kTouchContext_Menu);
          CHECK(play.context == kTouchContext_Gameplay);
          CheckLayoutGeometry(&menu, w, h, &insetSets[in]);
          CheckLayoutGeometry(&play, w, h, &insetSets[in]);

          // Menu: four directions + OK + Back, no stick
          CHECK(menu.numButtons == 6);
          CHECK(!menu.stick.enabled && !menu.dpad.enabled);
          CHECK(FindButton(&menu, kTouchControl_MenuConfirm));
          CHECK(FindButton(&menu, kTouchControl_MenuBack));

          // Gameplay: every action Nanosaur needs is reachable
          static const TouchControlId kActions[] = {
              kTouchControl_Attack,     kTouchControl_Jump,
              kTouchControl_PickUp,     kTouchControl_JetUp,
              kTouchControl_JetDown,    kTouchControl_NextWeapon,
              kTouchControl_CameraMode, kTouchControl_Pause,
          };
          for (size_t k = 0; k < sizeof(kActions) / sizeof(kActions[0]); k++)
            CHECK(FindButton(&play, kActions[k]) != NULL);

          if (move == kTouchMoveLayout_DPad) {
            CHECK(play.dpad.enabled && !play.stick.enabled);
            CHECK(FindButton(&play, kTouchControl_DirUp));
          } else {
            CHECK(play.stick.enabled && !play.dpad.enabled);
            CHECK(play.stick.floating == (move == kTouchMoveLayout_FloatingStick));
            CHECK(!FindButton(&play, kTouchControl_DirUp));
          }

          // Movement on the left half, actions on the right half
          const TouchButtonSpec *fire = FindButton(&play, kTouchControl_Attack);
          CHECK(fire->cx > 0.0f);
          if (play.stick.enabled)
            CHECK(play.stick.restX < 0.0f);
        }
      }
    }
  }

  // Larger scale gives larger buttons (on a screen wide enough not to clamp)
  TouchConfig small = DefaultConfig(), large = DefaultConfig();
  small.scale = kTouchScale_Small;
  large.scale = kTouchScale_Large;
  TouchLayout ls, ll;
  TouchSafeInsets none = {0};
  TouchControls_ComputeLayout(1040.0f, 480.0f, &none, kTouchContext_Gameplay,
                              &small, &ls);
  TouchControls_ComputeLayout(1040.0f, 480.0f, &none, kTouchContext_Gameplay,
                              &large, &ll);
  CHECK(FindButton(&ll, kTouchControl_Attack)->diameter >
        FindButton(&ls, kTouchControl_Attack)->diameter);

  // Opacity and scale helpers are ordered and bounded
  for (int o = 0; o < NUM_TOUCH_OPACITY_LEVELS; o++) {
    float idle = TouchControls_GetOpacityAlpha((uint8_t)o, false);
    float pressed = TouchControls_GetOpacityAlpha((uint8_t)o, true);
    CHECK(idle > 0.0f && idle < pressed && pressed <= 1.0f);
  }
  CHECK(TouchControls_GetScaleMultiplier(kTouchScale_Small) <
        TouchControls_GetScaleMultiplier(kTouchScale_Medium));
  CHECK(TouchControls_GetScaleMultiplier(kTouchScale_Medium) <
        TouchControls_GetScaleMultiplier(kTouchScale_Large));
  CHECK(TouchControls_ResolveDefaultScale(true, false) == kTouchScale_Large);
  CHECK(TouchControls_ResolveDefaultScale(true, true) == kTouchScale_Medium);
  CHECK(TouchControls_ResolveDefaultScale(false, true) == kTouchScale_Medium);
}

static void RevealOverlay(TouchControllerState *state, const TouchConfig *cfg,
                          const TouchLayout *menu) {
  CHECK(TouchControls_HandleFingerDown(state, cfg, menu, 1,
                                       SDL_TOUCH_DEVICE_DIRECT, "", 9999, 0.5f,
                                       0.5f));
  TouchControls_HandleFingerUp(state, 1, 9999);
  TouchControls_Evaluate(state, cfg, menu);
}

static void TestStickAndDPadMovement(void) {
  TouchSafeInsets none = {0};
  TouchConfig cfg = DefaultConfig();
  TouchLayout menu, play;
  TouchControls_ComputeLayout(854.0f, 480.0f, &none, kTouchContext_Menu, &cfg,
                              &menu);
  TouchControls_ComputeLayout(854.0f, 480.0f, &none, kTouchContext_Gameplay,
                              &cfg, &play);

  TouchControllerState state;
  TouchControls_Reset(&state);
  RevealOverlay(&state, &cfg, &menu);
  TouchControls_Evaluate(&state, &cfg, &play);

  const TouchStickSpec *st = &play.stick;
  float travel = st->inputTravel;

  struct {
    float dx, dy;
    bool fwd, back, left, right;
  } cases[] = {
      {0.0f, 0.0f, false, false, false, false},       // centred
      {0.0f, -0.2f, false, false, false, false},      // inside dead band
      {0.0f, -1.0f, true, false, false, false},       // forward
      {0.0f, 1.0f, false, true, false, false},        // backward
      {-1.0f, 0.0f, false, false, true, false},       // turn left
      {1.0f, 0.0f, false, false, false, true},        // turn right
      {-0.7f, -0.7f, true, false, true, false},       // forward + left
      {0.7f, 0.7f, false, true, false, true},         // backward + right
      {3.0f, 0.0f, false, false, false, true},        // beyond rim clamps
  };

  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    SDL_FingerID fid = (SDL_FingerID)(500 + i);
    float x = NormX(&play, st->restX), y = NormY(&play, st->restY);
    CHECK(TouchControls_HandleFingerDown(&state, &cfg, &play, 1,
                                         SDL_TOUCH_DEVICE_DIRECT, "", fid, x,
                                         y));
    TouchControls_HandleFingerMotion(
        &state, &play, 1, SDL_TOUCH_DEVICE_DIRECT, "", fid,
        NormX(&play, st->restX + cases[i].dx * travel),
        NormY(&play, st->restY + cases[i].dy * travel));
    TouchControls_Evaluate(&state, &cfg, &play);
    CHECK(state.output.forward == cases[i].fwd);
    CHECK(state.output.backward == cases[i].back);
    CHECK(state.output.turnLeft == cases[i].left);
    CHECK(state.output.turnRight == cases[i].right);
    CHECK(fabsf(state.output.moveX) <= 1.0001f);
    CHECK(fabsf(state.output.moveY) <= 1.0001f);
    TouchControls_HandleFingerUp(&state, 1, fid);
    TouchControls_Evaluate(&state, &cfg, &play);
    CHECK(!state.stickFingerActive);
    CHECK(!state.output.forward && !state.output.turnRight);
  }

  // A second finger can fire while the stick is held
  {
    float x = NormX(&play, st->restX), y = NormY(&play, st->restY);
    CHECK(TouchControls_HandleFingerDown(&state, &cfg, &play, 1,
                                         SDL_TOUCH_DEVICE_DIRECT, "", 600, x,
                                         y - travel / play.logicalHeight));
    const TouchButtonSpec *fire = FindButton(&play, kTouchControl_Attack);
    CHECK(TouchControls_HandleFingerDown(&state, &cfg, &play, 1,
                                         SDL_TOUCH_DEVICE_DIRECT, "", 601,
                                         NormX(&play, fire->cx),
                                         NormY(&play, fire->cy)));
    TouchControls_Evaluate(&state, &cfg, &play);
    CHECK(state.output.forward);
    CHECK(state.output.attack);
    TouchControls_HandleFingerUp(&state, 1, 600);
    TouchControls_HandleFingerUp(&state, 1, 601);
  }

  // Floating stick: anchors where the thumb lands
  {
    TouchConfig fcfg = cfg;
    fcfg.moveLayout = kTouchMoveLayout_FloatingStick;
    TouchLayout fplay;
    TouchControls_ComputeLayout(854.0f, 480.0f, &none, kTouchContext_Gameplay,
                                &fcfg, &fplay);
    TouchControls_Evaluate(&state, &fcfg, &fplay);
    float ax = (fplay.stick.zoneMinX + fplay.stick.zoneMaxX) * 0.5f;
    float ay = (fplay.stick.zoneMinY + fplay.stick.zoneMaxY) * 0.5f;
    CHECK(TouchControls_HandleFingerDown(&state, &fcfg, &fplay, 1,
                                         SDL_TOUCH_DEVICE_DIRECT, "", 700,
                                         NormX(&fplay, ax), NormY(&fplay, ay)));
    CHECK(state.stickFingerActive);
    TouchControls_Evaluate(&state, &fcfg, &fplay);
    CHECK(!state.output.forward && !state.output.turnLeft);
    CHECK(fabsf(state.stickAnchorX - ax) < 0.01f);
    TouchControls_HandleFingerMotion(
        &state, &fplay, 1, SDL_TOUCH_DEVICE_DIRECT, "", 700,
        NormX(&fplay, ax - fplay.stick.inputTravel), NormY(&fplay, ay));
    TouchControls_Evaluate(&state, &fcfg, &fplay);
    CHECK(state.output.turnLeft);
    TouchControls_HandleFingerUp(&state, 1, 700);

    // A touch on the right half never claims the floating stick
    const TouchButtonSpec *jump = FindButton(&fplay, kTouchControl_Jump);
    CHECK(TouchControls_HandleFingerDown(&state, &fcfg, &fplay, 1,
                                         SDL_TOUCH_DEVICE_DIRECT, "", 701,
                                         NormX(&fplay, jump->cx),
                                         NormY(&fplay, jump->cy)));
    CHECK(!state.stickFingerActive);
    TouchControls_Evaluate(&state, &fcfg, &fplay);
    CHECK(state.output.jump);
    TouchControls_HandleFingerUp(&state, 1, 701);
  }

  // D-pad: eight-way resolution from the pad centre
  {
    TouchConfig dcfg = cfg;
    dcfg.moveLayout = kTouchMoveLayout_DPad;
    TouchLayout dplay;
    TouchControls_ComputeLayout(854.0f, 480.0f, &none, kTouchContext_Gameplay,
                                &dcfg, &dplay);
    TouchControls_Evaluate(&state, &dcfg, &dplay);
    const TouchDPadSpec *pad = &dplay.dpad;
    float r = pad->radius * 0.6f;

    struct {
      float dx, dy;
      bool fwd, back, left, right;
    } dc[] = {
        {0, -r, true, false, false, false},
        {0, r, false, true, false, false},
        {-r, 0, false, false, true, false},
        {r, 0, false, false, false, true},
        {-r * 0.7f, -r * 0.7f, true, false, true, false},
        {r * 0.7f, -r * 0.7f, true, false, false, true},
        {0, 0, false, false, false, false}, // dead centre
    };
    for (size_t i = 0; i < sizeof(dc) / sizeof(dc[0]); i++) {
      SDL_FingerID fid = (SDL_FingerID)(800 + i);
      CHECK(TouchControls_HandleFingerDown(
          &state, &dcfg, &dplay, 1, SDL_TOUCH_DEVICE_DIRECT, "", fid,
          NormX(&dplay, pad->cx + dc[i].dx), NormY(&dplay, pad->cy + dc[i].dy)));
      TouchControls_Evaluate(&state, &dcfg, &dplay);
      CHECK(state.output.forward == dc[i].fwd);
      CHECK(state.output.backward == dc[i].back);
      CHECK(state.output.turnLeft == dc[i].left);
      CHECK(state.output.turnRight == dc[i].right);
      TouchControls_HandleFingerUp(&state, 1, fid);
      TouchControls_Evaluate(&state, &dcfg, &dplay);
    }
  }
}

static void TestSameFrameTapCrossDeviceAndPruning(void) {
  TouchControllerState state;
  TouchControls_Reset(&state);
  TouchConfig cfg = DefaultConfig();
  TouchSafeInsets none = {0};
  TouchLayout menu, play;
  TouchControls_ComputeLayout(854.0f, 480.0f, &none, kTouchContext_Menu, &cfg,
                              &menu);
  TouchControls_ComputeLayout(854.0f, 480.0f, &none, kTouchContext_Gameplay,
                              &cfg, &play);
  RevealOverlay(&state, &cfg, &menu);

  // 1. Same-frame FINGER_DOWN + FINGER_UP registers for exactly one evaluation
  const TouchButtonSpec *ok = FindButton(&menu, kTouchControl_MenuConfirm);
  CHECK(TouchControls_HandleFingerDown(&state, &cfg, &menu, 1,
                                       SDL_TOUCH_DEVICE_DIRECT, "", 1,
                                       NormX(&menu, ok->cx),
                                       NormY(&menu, ok->cy)));
  TouchControls_HandleFingerUp(&state, 1, 1);
  TouchControls_Evaluate(&state, &cfg, &menu);
  CHECK(state.output.uiConfirm);
  TouchControls_Evaluate(&state, &cfg, &menu);
  CHECK(!state.output.uiConfirm);

  // 2. A held gameplay finger doesn't bleed into the pause menu
  const TouchButtonSpec *pause = FindButton(&play, kTouchControl_Pause);
  TouchControls_Evaluate(&state, &cfg, &play);
  CHECK(TouchControls_HandleFingerDown(&state, &cfg, &play, 1,
                                       SDL_TOUCH_DEVICE_DIRECT, "", 2,
                                       NormX(&play, pause->cx),
                                       NormY(&play, pause->cy)));
  TouchControls_Evaluate(&state, &cfg, &play);
  CHECK(state.output.pause);
  TouchControls_Evaluate(&state, &cfg, &menu); // pause menu opens
  CHECK(!state.output.pause && !state.output.uiConfirm && !state.output.uiBack);
  TouchControls_HandleFingerUp(&state, 1, 2);

  // 2b. A tap in the first frame after pausing still reaches the menu: the
  // frame starts by syncing the context, so only the held gameplay finger goes.
  TouchControls_Evaluate(&state, &cfg, &play);
  CHECK(TouchControls_HandleFingerDown(&state, &cfg, &play, 1,
                                       SDL_TOUCH_DEVICE_DIRECT, "", 3,
                                       NormX(&play, pause->cx),
                                       NormY(&play, pause->cy)));
  TouchControls_Evaluate(&state, &cfg, &play);
  CHECK(state.output.pause);
  TouchControls_SyncContext(&state, &menu); // pause-menu frame begins
  CHECK(TouchControls_HandleFingerDown(&state, &cfg, &menu, 1,
                                       SDL_TOUCH_DEVICE_DIRECT, "", 4,
                                       NormX(&menu, ok->cx),
                                       NormY(&menu, ok->cy)));
  TouchControls_HandleFingerUp(&state, 1, 4);
  TouchControls_Evaluate(&state, &cfg, &menu);
  CHECK(state.output.uiConfirm && !state.output.pause);
  TouchControls_HandleFingerUp(&state, 1, 3);

  // 3. FINGER_UP from another device with the same finger ID doesn't release
  TouchControls_Evaluate(&state, &cfg, &play);
  float sx = NormX(&play, play.stick.restX), sy = NormY(&play, play.stick.restY);
  CHECK(TouchControls_HandleFingerDown(&state, &cfg, &play, 100,
                                       SDL_TOUCH_DEVICE_DIRECT, "", 1, sx, sy));
  TouchControls_HandleFingerMotion(&state, &play, 100, SDL_TOUCH_DEVICE_DIRECT,
                                   "", 1, sx + 0.2f, sy);
  TouchControls_HandleFingerUp(&state, 200, 1);
  TouchControls_Evaluate(&state, &cfg, &play);
  CHECK(state.stickFingerActive);
  CHECK(state.output.turnRight);

  // 4. Ghost fingers survive the grace period, then get pruned
  TouchLiveFinger wrongDevice = {.touchId = 200, .fingerId = 1};
  for (int frame = 0; frame < 3; frame++) {
    TouchControls_PruneMissingFingers(&state, &wrongDevice, 1, 3);
    CHECK(state.stickFingerActive);
  }
  TouchControls_PruneMissingFingers(&state, &wrongDevice, 1, 3);
  CHECK(!state.stickFingerActive);
  TouchControls_Evaluate(&state, &cfg, &play);
  CHECK(!state.output.turnRight);

  // 5. With every finger slot taken, an extra finger can't claim the stick
  TouchControls_Reset(&state);
  RevealOverlay(&state, &cfg, &menu);
  TouchControls_Evaluate(&state, &cfg, &play);
  const TouchButtonSpec *fire = FindButton(&play, kTouchControl_Attack);
  for (int i = 0; i < TOUCH_MAX_FINGERS; i++) {
    CHECK(TouchControls_HandleFingerDown(&state, &cfg, &play, 100,
                                         SDL_TOUCH_DEVICE_DIRECT, "",
                                         (SDL_FingerID)(10 + i),
                                         NormX(&play, fire->cx),
                                         NormY(&play, fire->cy)));
  }
  CHECK(TouchControls_HandleFingerDown(&state, &cfg, &play, 100,
                                       SDL_TOUCH_DEVICE_DIRECT, "", 999, sx,
                                       sy));
  CHECK(!state.stickFingerActive);

  // 6. Hiding releases everything
  TouchControls_Hide(&state);
  TouchControls_Evaluate(&state, &cfg, &play);
  CHECK(!state.visible && !state.output.attack);
}

static void TestArtAtlas(void) {
  size_t size = (size_t)TOUCH_ART_ATLAS_SIZE * TOUCH_ART_ATLAS_SIZE * 4;
  uint8_t *px = (uint8_t *)malloc(size);
  CHECK(px != NULL);
  TouchArt_BuildAtlas(px);

  CHECK(NUM_TOUCH_ART_CELLS <= TOUCH_ART_GRID * TOUCH_ART_GRID);

  for (int cell = 0; cell < NUM_TOUCH_ART_CELLS; cell++) {
    int cx0 = (cell % TOUCH_ART_GRID) * TOUCH_ART_CELL_SIZE;
    int cy0 = (cell / TOUCH_ART_GRID) * TOUCH_ART_CELL_SIZE;
    int opaque = 0;
    for (int y = 0; y < TOUCH_ART_CELL_SIZE; y++) {
      for (int x = 0; x < TOUCH_ART_CELL_SIZE; x++) {
        uint8_t a = px[4 * ((size_t)(cy0 + y) * TOUCH_ART_ATLAS_SIZE + cx0 + x) + 3];
        if (a > 200)
          opaque++;
        // Cell borders stay clear so mip levels never bleed between cells
        if (x < 2 || y < 2 || x >= TOUCH_ART_CELL_SIZE - 2 ||
            y >= TOUCH_ART_CELL_SIZE - 2)
          CHECK(a == 0);
      }
    }
    // Every cell has a solid shape of reasonable size
    CHECK(opaque > TOUCH_ART_CELL_SIZE * TOUCH_ART_CELL_SIZE / 40);
  }

  // UV helpers: in range, and mirroring swaps edges
  for (int g = kTouchGlyph_None + 1; g < NUM_TOUCH_GLYPHS; g++) {
    TouchArtUV uv;
    CHECK(TouchArt_GetGlyphUV((TouchGlyph)g, &uv));
    CHECK(uv.u0 >= 0.0f && uv.u0 <= 1.0f && uv.u1 >= 0.0f && uv.u1 <= 1.0f);
    CHECK(uv.v0 >= 0.0f && uv.v0 <= 1.0f && uv.v1 >= 0.0f && uv.v1 <= 1.0f);
  }
  CHECK(!TouchArt_GetGlyphUV(kTouchGlyph_None, NULL));
  TouchArtUV up, down, left, right;
  TouchArt_GetGlyphUV(kTouchGlyph_ArrowUp, &up);
  TouchArt_GetGlyphUV(kTouchGlyph_ArrowDown, &down);
  TouchArt_GetGlyphUV(kTouchGlyph_ArrowLeft, &left);
  TouchArt_GetGlyphUV(kTouchGlyph_ArrowRight, &right);
  CHECK(up.v0 == down.v1 && up.v1 == down.v0 && up.u0 == down.u0);
  CHECK(left.u0 == right.u1 && left.u1 == right.u0 && left.v0 == right.v0);

  free(px);
}

int main(void) {
  TestDeviceFiltering();
  TestActivationAndHiding();
  TestLayoutsAcrossScreens();
  TestStickAndDPadMovement();
  TestSameFrameTapCrossDeviceAndPruning();
  TestArtAtlas();
  printf("PASS: TouchControlsTests\n");
  return 0;
}
