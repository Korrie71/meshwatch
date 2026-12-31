#pragma once
struct SimSpeaker { void tone(float, uint32_t, int = 0, bool = true) {} };
struct SimM5 { SimSpeaker Speaker; };
static SimM5 M5;
