/**
 * @file
 * @brief ImGui drawing helpers for audio time views (rulers, envelopes, VU).
 */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <imgui.h>

#include "file/AudioFile.h"
#include "mixer/GainEnv.h"

namespace rigkit {
namespace audio {

constexpr float kRulerH = 24.f;
constexpr float kFlagW = 10.f;
constexpr float kFlagH = 8.f;
constexpr float kHandleHit = 12.f;

std::string formatDuration(float seconds);
std::string formatExact(double seconds);
const char* layoutName(int channels);
void readStereo(const AudioFile& file, double srcFrame, float& left, float& right);
double niceTick(double spanSec);
void drawTimeRuler(ImDrawList* dl, float x, float y, float w, float h, double viewStart,
				   double viewFrames, double sampleRate, std::vector<float>* ticks = nullptr);

float xAt(double frame, double viewStart, double viewFrames, float x, float w);
float gainYAt(float y, float h, float gain);
float gainFromY(float y, float h, float my);
void drawGainEnv(ImDrawList* dl, const std::vector<GainCmd>& env, double viewStart,
				 double viewFrames, float x, float y, float w, float h, int selIndex, bool handles);

void drawStartFlag(ImDrawList* dl, float x, float yTop, float yBot, ImU32 line, ImU32 fill);
void drawEndFlag(ImDrawList* dl, float x, float yTop, float yBot, ImU32 line, ImU32 fill);
ImU32 playheadCol();
void drawPlayhead(ImDrawList* dl, float x, float yTop, float yBot, ImU32 col);
float playheadHintX(float px, float x0, float x1);
void drawPlayheadHint(ImDrawList* dl, float px, float x0, float x1, float yTop, ImU32 col);
void drawPlayheadLine(ImDrawList* dl, float px, float x0, float x1, float yTop, float yBot,
					  ImU32 col);
void revealFrame(double& viewStart, double viewFrames, double frame, double total);
void drawMarkerFlag(ImDrawList* dl, float x, float yTop, float yBot, const char* label, ImU32 col);
bool hitFlagHead(float mx, float my, float flagX, float yTop, bool start);
bool hitPlayheadHandle(float mx, float my, float px, float yTop);
bool hitMarkerHead(float mx, float my, float x, float yTop);
void drawVu(ImDrawList* dl, float x, float y, float w, float h, float level);

/** @brief One overview column: lowest and highest sample in the bin. */
struct WaveBin {
	float mn = 0.f;
	float mx = 0.f;
};

/**
 * @brief Draw a file waveform for a visible frame window.
 * @details Columns that cover at least `binFrames` samples read `bins`
 * (interleaved by channel, `binCount` bins per channel). Narrower columns
 * read samples, down to individual points when zoomed in. Pass null `bins`
 * to always read samples.
 */
void drawFileWaveform(ImDrawList* dl, const AudioFile& file, const WaveBin* bins, int binCount,
					  int binFrames, double viewStart, double viewFrames, float x, float y, float w,
					  float h);

} // namespace audio
} // namespace rigkit
