//
// touch_input.h
// Runtime glue between SDL touch events, the touch overlay state machine,
// the game's input needs, and the renderer.
//

#pragma once

#include <SDL3/SDL.h>
#include "touch_controls.h"

#ifdef __cplusplus
extern "C" {
#endif

// Clears all touch state. Call once per session before polling events.
void TouchInput_Reset(void);

// Call at the start of each input frame, before polling SDL events.
void TouchInput_BeginFrame(void);

// Feed every polled SDL event through here.
void TouchInput_HandleEvent(const SDL_Event* event);

// Call after all events are polled: prunes ghost fingers and evaluates the overlay.
void TouchInput_EndFrame(void);

// Current overlay output (all false when hidden).
const TouchOutputState* TouchInput_GetOutput(void);

// True if the overlay is currently shown.
bool TouchInput_IsVisible(void);

// True if a direct-touch tap started during the current input frame.
bool TouchInput_TappedThisFrame(void);

// Hides the overlay and releases every finger.
void TouchInput_Hide(void);

// Releases every finger (e.g. on focus loss or backgrounding) without hiding.
void TouchInput_ClearFingers(void);

// Draws the overlay on top of the current frame. Called right before presenting.
void TouchInput_DrawOverlay(void);

// Frees GPU resources. Call before the GL context is destroyed.
void TouchInput_DisposeGraphics(void);

#ifdef __cplusplus
}
#endif
