//
// touch_controls.h
// Context-aware touch overlay for Nanosaur: layout, direct-touch device
// filtering, and the finger state machine. Kept free of GL and window state so
// unit tests can exercise every path.
//

#pragma once

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TOUCH_MAX_FINGERS 10
#define TOUCH_MAX_LAYOUT_BUTTONS 14

// Digital thresholds for the movement stick (fraction of full deflection).
#define TOUCH_STICK_FORWARD_THRESHOLD 0.35f
#define TOUCH_STICK_TURN_THRESHOLD 0.30f

typedef enum {
  kTouchOverlayMode_Auto = 0, // Hidden on boot; appears on a direct touchscreen press, hides on other input
  kTouchOverlayMode_Off = 1,  // Gameplay overlay disabled; menu touches stay enabled so touch-only devices are never stranded
  NUM_TOUCH_OVERLAY_MODES
} TouchOverlayMode;

typedef enum {
  kTouchMoveLayout_FixedStick = 0,    // Stick anchored at the bottom-left corner
  kTouchMoveLayout_FloatingStick = 1, // Stick appears wherever the left thumb lands
  kTouchMoveLayout_DPad = 2,          // Eight-way directional pad
  NUM_TOUCH_MOVE_LAYOUTS
} TouchMoveLayout;

typedef enum {
  kTouchOpacity_Low = 0,
  kTouchOpacity_Medium = 1,
  kTouchOpacity_High = 2,
  NUM_TOUCH_OPACITY_LEVELS
} TouchOpacityLevel;

typedef enum {
  kTouchScale_Small = 0,
  kTouchScale_Medium = 1,
  kTouchScale_Large = 2,
  NUM_TOUCH_SCALE_LEVELS
} TouchScaleLevel;

typedef enum {
  kTouchContext_Menu = 0,
  kTouchContext_Gameplay = 1,
} TouchContext;

typedef enum {
  kTouchControl_None = 0,
  kTouchControl_DirUp,
  kTouchControl_DirDown,
  kTouchControl_DirLeft,
  kTouchControl_DirRight,
  kTouchControl_MenuConfirm,
  kTouchControl_MenuBack,
  kTouchControl_Attack,
  kTouchControl_Jump,
  kTouchControl_PickUp,
  kTouchControl_JetUp,
  kTouchControl_JetDown,
  kTouchControl_NextWeapon,
  kTouchControl_CameraMode,
  kTouchControl_Pause,
  NUM_TOUCH_CONTROLS
} TouchControlId;

// Artwork drawn inside a button. The overlay renderer owns the actual pixels.
typedef enum {
  kTouchGlyph_None = 0,
  kTouchGlyph_ArrowUp,
  kTouchGlyph_ArrowDown,
  kTouchGlyph_ArrowLeft,
  kTouchGlyph_ArrowRight,
  kTouchGlyph_Confirm,
  kTouchGlyph_Back,
  kTouchGlyph_Attack,
  kTouchGlyph_Jump,
  kTouchGlyph_PickUp,
  kTouchGlyph_JetUp,
  kTouchGlyph_JetDown,
  kTouchGlyph_NextWeapon,
  kTouchGlyph_Camera,
  kTouchGlyph_Pause,
  NUM_TOUCH_GLYPHS
} TouchGlyph;

typedef struct {
  uint8_t overlayMode; // TouchOverlayMode
  uint8_t moveLayout;  // TouchMoveLayout
  uint8_t opacity;     // TouchOpacityLevel
  uint8_t scale;       // TouchScaleLevel
} TouchConfig;

// Safe-area insets as fractions [0, 0.40] of the full window dimensions.
typedef struct {
  float left;
  float right;
  float top;
  float bottom;
} TouchSafeInsets;

typedef struct {
  TouchControlId control;
  TouchGlyph glyph;
  float cx;
  float cy;
  float diameter;
  float hitRadius;
} TouchButtonSpec;

typedef struct {
  bool enabled;
  bool floating;
  float restX;
  float restY;
  float ringDiameter;
  float nubDiameter;
  float maxTravel;   // Visual nub travel radius inside the ring
  float inputTravel; // Thumb travel radius for full deflection (>= maxTravel)
  float claimRadius;
  float zoneMinX;
  float zoneMaxX;
  float zoneMinY;
  float zoneMaxY;
} TouchStickSpec;

// Gameplay D-pad: any finger inside the pad resolves to one of eight directions,
// so a single thumb can walk forward while turning.
typedef struct {
  bool enabled;
  float cx;
  float cy;
  float radius;     // Outer hit radius
  float deadRadius; // Centre dead zone
} TouchDPadSpec;

typedef struct {
  TouchContext context;
  float logicalWidth;
  float logicalHeight;
  float safeLeft;
  float safeRight;
  float safeTop;
  float safeBottom;
  TouchStickSpec stick;
  TouchDPadSpec dpad;
  int numButtons;
  TouchButtonSpec buttons[TOUCH_MAX_LAYOUT_BUTTONS];
} TouchLayout;

typedef struct {
  SDL_TouchID touchId;
  SDL_FingerID fingerId;
} TouchLiveFinger;

typedef struct {
  SDL_TouchID touchId;
  SDL_FingerID id;
  float normX;
  float normY;
  bool active;
  bool showOnly; // Finger revealed a hidden overlay; ignored for button hits until lifted
  int ghostFrames;
} TouchFingerSlot;

typedef struct {
  float moveX; // Stick deflection [-1, +1], right = +1
  float moveY; // Stick deflection [-1, +1], down = +1
  bool forward;
  bool backward;
  bool turnLeft;
  bool turnRight;
  bool attack;
  bool jump;
  bool pickUp;
  bool jetUp;
  bool jetDown;
  bool nextWeapon;
  bool cameraMode;
  bool pause;
  bool uiUp;
  bool uiDown;
  bool uiLeft;
  bool uiRight;
  bool uiConfirm;
  bool uiBack;
} TouchOutputState;

typedef struct {
  bool visible;
  bool freshTapPending;
  bool stickFingerActive;
  SDL_TouchID stickTouchId;
  SDL_FingerID stickFingerId;
  float stickAnchorX;
  float stickAnchorY;
  float stickX;
  float stickY;
  float mouseMotionAccum;
  TouchContext lastContext;
  TouchFingerSlot fingers[TOUCH_MAX_FINGERS];
  bool controlPressed[NUM_TOUCH_CONTROLS];
  bool latchedControlPressed[NUM_TOUCH_CONTROLS];
  TouchOutputState output;
} TouchControllerState;

void TouchControls_Reset(TouchControllerState *state);
void TouchControls_ClearFingers(TouchControllerState *state);
void TouchControls_Hide(TouchControllerState *state);

// True ONLY for genuine direct touchscreens (rejects mouse/pen-synthesized
// touch, trackpads, controller touchpads, styluses, and the like).
bool TouchControls_IsDirectTouchDeviceAllowed(SDL_TouchID touchID,
                                              SDL_TouchDeviceType deviceType,
                                              const char *deviceName);

float TouchControls_GetOpacityAlpha(uint8_t opacityLevel, bool pressed);
float TouchControls_GetScaleMultiplier(uint8_t scaleLevel);

// Default overlay scale: Large on phones, Medium on tablets and desktops.
uint8_t TouchControls_ResolveDefaultScale(bool isMobilePlatform,
                                          bool isTabletOrDesktopFormFactor);
uint8_t TouchControls_GetDefaultScale(void);

// Computes the logical coordinates of every control in the given context.
// Logical space is centred on the window ([-w/2, +w/2] x [-h/2, +h/2], Y down).
// Rendering and hit-testing both consume this layout, so they cannot drift.
void TouchControls_ComputeLayout(float logicalWidth, float logicalHeight,
                                 const TouchSafeInsets *insets,
                                 TouchContext context,
                                 const TouchConfig *config,
                                 TouchLayout *outLayout);

// Direct touchscreen finger down. Reveals the overlay when allowed.
// Returns true if the event was accepted as a direct touch.
bool TouchControls_HandleFingerDown(TouchControllerState *state,
                                    const TouchConfig *config,
                                    const TouchLayout *layout,
                                    SDL_TouchID touchID,
                                    SDL_TouchDeviceType deviceType,
                                    const char *deviceName,
                                    SDL_FingerID fingerID, float normX,
                                    float normY);

// Motion of an already-tracked finger. Never reveals a hidden overlay.
void TouchControls_HandleFingerMotion(TouchControllerState *state,
                                      const TouchLayout *layout,
                                      SDL_TouchID touchID,
                                      SDL_TouchDeviceType deviceType,
                                      const char *deviceName,
                                      SDL_FingerID fingerID, float normX,
                                      float normY);

void TouchControls_HandleFingerUp(TouchControllerState *state,
                                  SDL_TouchID touchID, SDL_FingerID fingerID);

// Hide immediately on keyboard, physical gamepad, or real mouse click/wheel.
void TouchControls_HandleOtherDeviceInput(TouchControllerState *state);

// Accumulate real (non-touch-emulated) mouse motion and hide once intentional.
void TouchControls_HandleMouseMotion(TouchControllerState *state, float dx,
                                     float dy);

// Drop ghost fingers missing from SDL's live finger list for > maxGhostFrames.
void TouchControls_PruneMissingFingers(TouchControllerState *state,
                                       const TouchLiveFinger *liveFingers,
                                       int numLiveFingers, int maxGhostFrames);

// Evaluate the active fingers against the layout to produce the output state.
// Clears held fingers when the layout switches between Menu and Gameplay while
// the overlay is visible. Call at the start of a frame, before its touch events,
// so only fingers held under the previous context are dropped.
void TouchControls_SyncContext(TouchControllerState *state,
                               const TouchLayout *layout);

void TouchControls_Evaluate(TouchControllerState *state,
                            const TouchConfig *config,
                            const TouchLayout *layout);

// Consume a pending direct-touch tap (used to skip splash screens and movies).
bool TouchControls_ConsumeFreshTap(TouchControllerState *state);

#ifdef __cplusplus
}
#endif
