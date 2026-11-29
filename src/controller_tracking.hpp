#pragma once
#include "input/controller_tracking.hpp"
namespace thief { namespace hands {
using namespace circle::motor::hands;
// Gameplay input is neutral during headset recovery. Controller loss is
// handled per hand by the mapper and never pauses simulation. Only rendering may
// use visualLatest(), which retains poses without replaying controller input.
Snapshot latest();
Snapshot atTime(XrTime);
Snapshot visualLatest();
} }
