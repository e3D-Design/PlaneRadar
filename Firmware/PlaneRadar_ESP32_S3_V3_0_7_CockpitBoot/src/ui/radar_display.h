#pragma once

namespace ui {

/** Draw the static sonar/radar grid (black disc, green overlay, labels). */
void radarDisplayDraw();

/** Redraw aircraft only (blits cached grid; no full-screen clear). */
void radarDisplayRefreshAircraft();

void radarDisplayDiagnostic(char command);
/** Wait for the last submitted frame before direct panel access (main task only). */
void radarDisplayWaitIdle();

}  // namespace ui
