#pragma once
// Call on UIKit's main thread before the app enters the background. Returning
// from false means prior Metal work completed and further GPU calls are gated.
void fo2MetalSetAppActive(bool active);
// Arm the render-thread measurement after the scenario reaches the race.
void fo2MetalBeginRaceBenchmark();
#ifndef FO2_PRODUCTION
void requestMetalDiagnosticMark();
#endif
