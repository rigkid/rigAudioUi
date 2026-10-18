#include "AudioDraw.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace rigkit {
namespace audio {

std::string formatDuration(float seconds) {
	if (seconds < 0.f) {
		seconds = 0.f;
	}
	const int total = static_cast<int>(seconds + 0.5f);
	char buf[32];
	const int h = total / 3600;
	const int m = (total / 60) % 60;
	const int s = total % 60;
	if (h > 0) {
		std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", h, m, s);
	} else {
		std::snprintf(buf, sizeof(buf), "%d:%02d", m, s);
	}
	return buf;
}

std::string formatExact(double seconds) {
	if (seconds < 0.0) {
		seconds = 0.0;
	}
	const int total = static_cast<int>(seconds);
	const int cs = static_cast<int>((seconds - static_cast<double>(total)) * 100.0);
	char buf[32];
	const int m = (total / 60) % 60;
	const int s = total % 60;
	std::snprintf(buf, sizeof(buf), "%d:%02d.%02d", m, s, cs);
	return buf;
}

const char* layoutName(int channels) {
	if (channels == 1) {
		return "mono";
	}
	if (channels == 2) {
		return "stereo";
	}
	return "multi";
}

void readStereo(const AudioFile& file, double srcFrame, float& left, float& right) {
	left = 0.f;
	right = 0.f;
	if (!file.loaded() || file.frames() == 0) {
		return;
	}
	const double last = static_cast<double>(file.frames() - 1);
	if (srcFrame < 0.0 || srcFrame > last) {
		return;
	}
	const auto i0 = static_cast<uint64_t>(srcFrame);
	const float frac = static_cast<float>(srcFrame - static_cast<double>(i0));
	const uint64_t i1 = i0 + 1 < file.frames() ? i0 + 1 : i0;
	if (file.channels() == 1) {
		const float a = file.sample(i0, 0);
		const float b = file.sample(i1, 0);
		left = a + (b - a) * frac;
		right = left;
		return;
	}
	const float l0 = file.sample(i0, 0);
	const float l1 = file.sample(i1, 0);
	const float r0 = file.sample(i0, 1);
	const float r1 = file.sample(i1, 1);
	left = l0 + (l1 - l0) * frac;
	right = r0 + (r1 - r0) * frac;
}

namespace {

void formatRulerLabel(char* buf, size_t n, double seconds, double tick) {
	if (n == 0) {
		return;
	}
	if (seconds < 0.0) {
		seconds = 0.0;
	}
	int scale = 1;
	if (tick < 0.01) {
		scale = 1000;
	} else if (tick < 0.1) {
		scale = 100;
	} else if (tick < 1.0) {
		scale = 10;
	}
	const long long units = std::llround(seconds * static_cast<double>(scale));
	long long whole = units / scale;
	const int frac = static_cast<int>(units % scale);
	const int sec = static_cast<int>(whole % 60);
	whole /= 60;
	const int min = static_cast<int>(whole % 60);
	const int hour = static_cast<int>(whole / 60);
	if (scale == 1) {
		if (hour > 0) {
			std::snprintf(buf, n, "%d:%02d:%02d", hour, min, sec);
		} else {
			std::snprintf(buf, n, "%d:%02d", min, sec);
		}
	} else if (scale == 10) {
		if (hour > 0) {
			std::snprintf(buf, n, "%d:%02d:%02d.%d", hour, min, sec, frac);
		} else {
			std::snprintf(buf, n, "%d:%02d.%d", min, sec, frac);
		}
	} else if (scale == 100) {
		if (hour > 0) {
			std::snprintf(buf, n, "%d:%02d:%02d.%02d", hour, min, sec, frac);
		} else {
			std::snprintf(buf, n, "%d:%02d.%02d", min, sec, frac);
		}
	} else if (hour > 0) {
		std::snprintf(buf, n, "%d:%02d:%02d.%03d", hour, min, sec, frac);
	} else {
		std::snprintf(buf, n, "%d:%02d.%03d", min, sec, frac);
	}
}

} // namespace

double niceTick(double spanSec) {
	const double raw = spanSec / 8.0;
	if (raw <= 0.0) {
		return 1.0;
	}
	const double expv = std::pow(10.0, std::floor(std::log10(raw)));
	const double n = raw / expv;
	if (n < 2.0) {
		return expv;
	}
	if (n < 5.0) {
		return 2.0 * expv;
	}
	return 5.0 * expv;
}

void drawTimeRuler(ImDrawList* dl, float x, float y, float w, float h, double viewStart,
				   double viewFrames, double sampleRate, std::vector<float>* ticks) {
	if (!dl || sampleRate <= 0.0 || viewFrames <= 0.0 || w < 1.f) {
		return;
	}
	const double spanSec = viewFrames / sampleRate;
	const double tick = niceTick(spanSec);
	if (tick <= 0.0) {
		return;
	}
	const double startSec = viewStart / sampleRate;
	const double endSec = startSec + spanSec;
	double first = std::ceil((startSec - 1e-9) / tick) * tick;
	if (first < startSec - tick * 0.5) {
		first += tick;
	}
	const ImU32 col = ImGui::GetColorU32(ImGuiCol_TextDisabled);
	float nextX = x;
	for (int i = 0; i < 64; ++i) {
		const double t = first + tick * static_cast<double>(i);
		if (t > endSec + tick * 0.01) {
			break;
		}
		const float tx = xAt(t * sampleRate, viewStart, viewFrames, x, w);
		if (tx < x || tx > x + w) {
			continue;
		}
		if (ticks) {
			ticks->push_back(tx);
		}
		dl->AddLine(ImVec2(tx, y + 8.f), ImVec2(tx, y + h), col);
		char lab[32];
		formatRulerLabel(lab, sizeof(lab), std::max(0.0, t), tick);
		const float tw = ImGui::CalcTextSize(lab).x;
		const float lx = tx + 2.f;
		if (lx >= nextX && lx + tw <= x + w + 1.f) {
			dl->AddText(ImVec2(lx, y + 1.f), col, lab);
			nextX = lx + tw + 8.f;
		}
	}
}

float xAt(double frame, double viewStart, double viewFrames, float x, float w) {
	if (viewFrames <= 0.0 || w < 1.f) {
		return x;
	}
	return x + static_cast<float>((frame - viewStart) / viewFrames) * w;
}

float gainYAt(float y, float h, float gain) {
	return y + (1.f - std::clamp(gain, 0.f, 1.f)) * h;
}

float gainFromY(float y, float h, float my) {
	if (h < 1.f) {
		return 1.f;
	}
	return std::clamp(1.f - (my - y) / h, 0.f, 1.f);
}

void drawGainEnv(ImDrawList* dl, const std::vector<GainCmd>& env, double viewStart,
				 double viewFrames, float x, float y, float w, float h, int selIndex,
				 bool handles) {
	if (env.size() < 2 || viewFrames <= 0.0 || w < 1.f || h < 1.f) {
		return;
	}
	const ImU32 line = ImGui::GetColorU32(ImGuiCol_Text);
	const ImU32 dim = ImGui::GetColorU32(ImGuiCol_Text, 0.45f);
	const ImU32 fill = ImGui::GetColorU32(ImGuiCol_PlotLines, 0.35f);
	constexpr int kSeg = 24;
	const GainCmd* prev = nullptr;
	for (const auto& cmd : env) {
		if (!prev || cmd.type == GainCmd::Type::MoveTo) {
			prev = &cmd;
			continue;
		}
		ImVec2 last(xAt(prev->x, viewStart, viewFrames, x, w), gainYAt(y, h, prev->y));
		for (int i = 1; i <= kSeg; ++i) {
			const double t = static_cast<double>(i) / static_cast<double>(kSeg);
			const double fx = bezier1(prev->x, cmd.c1x, cmd.c2x, cmd.x, t);
			const float gy = bezierGainY(*prev, cmd, t);
			const ImVec2 p(xAt(fx, viewStart, viewFrames, x, w), gainYAt(y, h, gy));
			dl->AddLine(last, p, line, 1.5f);
			last = p;
		}
		prev = &cmd;
	}
	for (size_t i = 0; i < env.size(); ++i) {
		const auto& cmd = env[i];
		const float px = xAt(cmd.x, viewStart, viewFrames, x, w);
		const float py = gainYAt(y, h, cmd.y);
		const bool sel = static_cast<int>(i) == selIndex;
		dl->AddCircleFilled(ImVec2(px, py), sel ? 5.f : 3.5f, sel ? line : fill);
		dl->AddCircle(ImVec2(px, py), sel ? 5.f : 3.5f, line);
		if (handles && sel) {
			if (cmd.type == GainCmd::Type::CubicTo) {
				const float hx = xAt(cmd.c2x, viewStart, viewFrames, x, w);
				const float hy = gainYAt(y, h, cmd.c2y);
				dl->AddLine(ImVec2(px, py), ImVec2(hx, hy), dim);
				dl->AddCircleFilled(ImVec2(hx, hy), 3.5f, dim);
			}
			if (i + 1 < env.size() && env[i + 1].type == GainCmd::Type::CubicTo) {
				const auto& n = env[i + 1];
				const float hx = xAt(n.c1x, viewStart, viewFrames, x, w);
				const float hy = gainYAt(y, h, n.c1y);
				dl->AddLine(ImVec2(px, py), ImVec2(hx, hy), dim);
				dl->AddCircleFilled(ImVec2(hx, hy), 3.5f, dim);
			}
		}
	}
}

void drawStartFlag(ImDrawList* dl, float x, float yTop, float yBot, ImU32 line, ImU32 fill) {
	dl->AddLine(ImVec2(x, yTop), ImVec2(x, yBot), line, 1.5f);
	dl->AddTriangleFilled(ImVec2(x, yTop), ImVec2(x + kFlagW, yTop + kFlagH * 0.5f),
						  ImVec2(x, yTop + kFlagH), fill);
	dl->AddTriangle(ImVec2(x, yTop), ImVec2(x + kFlagW, yTop + kFlagH * 0.5f),
					ImVec2(x, yTop + kFlagH), line);
}

void drawEndFlag(ImDrawList* dl, float x, float yTop, float yBot, ImU32 line, ImU32 fill) {
	dl->AddLine(ImVec2(x, yTop), ImVec2(x, yBot), line, 1.5f);
	dl->AddTriangleFilled(ImVec2(x, yTop), ImVec2(x - kFlagW, yTop + kFlagH * 0.5f),
						  ImVec2(x, yTop + kFlagH), fill);
	dl->AddTriangle(ImVec2(x, yTop), ImVec2(x - kFlagW, yTop + kFlagH * 0.5f),
					ImVec2(x, yTop + kFlagH), line);
}

ImU32 playheadCol() {
	return IM_COL32(255, 214, 50, 255);
}

void drawPlayhead(ImDrawList* dl, float x, float yTop, float yBot, ImU32 col) {
	dl->AddLine(ImVec2(x, yTop), ImVec2(x, yBot), col, 2.f);
	dl->AddTriangleFilled(ImVec2(x - 6.f, yTop), ImVec2(x + 6.f, yTop), ImVec2(x, yTop + 9.f), col);
}

float playheadHintX(float px, float x0, float x1) {
	if (px < x0 - 1.f) {
		return x0 + 7.f;
	}
	if (px > x1 + 1.f) {
		return x1 - 7.f;
	}
	return px;
}

void drawPlayheadHint(ImDrawList* dl, float px, float x0, float x1, float yTop, ImU32 col) {
	const bool left = px < x0 - 1.f;
	const float ex = playheadHintX(px, x0, x1);
	if (left) {
		dl->AddTriangleFilled(ImVec2(ex + 5.f, yTop + 1.f), ImVec2(ex - 4.f, yTop + 6.f),
							  ImVec2(ex + 5.f, yTop + 11.f), col);
	} else {
		dl->AddTriangleFilled(ImVec2(ex - 5.f, yTop + 1.f), ImVec2(ex + 4.f, yTop + 6.f),
							  ImVec2(ex - 5.f, yTop + 11.f), col);
	}
}

void drawPlayheadLine(ImDrawList* dl, float px, float x0, float x1, float yTop, float yBot,
					  ImU32 col) {
	if (px >= x0 - 1.f && px <= x1 + 1.f) {
		dl->AddLine(ImVec2(px, yTop), ImVec2(px, yBot), col, 2.f);
		return;
	}
	const float ex = playheadHintX(px, x0, x1);
	dl->AddLine(ImVec2(ex, yTop), ImVec2(ex, yBot), col, 2.f);
}

void revealFrame(double& viewStart, double viewFrames, double frame, double total) {
	viewStart = std::max(0.0, frame - viewFrames * 0.15);
	viewStart = std::clamp(viewStart, 0.0, std::max(0.0, total - viewFrames));
}

void drawMarkerFlag(ImDrawList* dl, float x, float yTop, float yBot, const char* label, ImU32 col) {
	dl->AddLine(ImVec2(x, yTop), ImVec2(x, yBot), col, 1.f);
	dl->AddTriangleFilled(ImVec2(x, yTop + 2.f), ImVec2(x + 8.f, yTop + 7.f),
						  ImVec2(x, yTop + 12.f), col);
	if (label && label[0] != '\0') {
		dl->AddText(ImVec2(x + 9.f, yTop + 1.f), col, label);
	}
}

bool hitFlagHead(float mx, float my, float flagX, float yTop, bool start) {
	const float x0 = start ? flagX - 2.f : flagX - kFlagW - 2.f;
	const float x1 = start ? flagX + kFlagW + 2.f : flagX + 2.f;
	return mx >= x0 && mx <= x1 && my >= yTop && my <= yTop + kHandleHit;
}

bool hitPlayheadHandle(float mx, float my, float px, float yTop) {
	return std::abs(mx - px) <= 8.f && my >= yTop - 1.f && my <= yTop + kHandleHit;
}

bool hitMarkerHead(float mx, float my, float x, float yTop) {
	return mx >= x - 2.f && mx <= x + 10.f && my >= yTop && my <= yTop + 14.f;
}

namespace {

void columnExtrema(const AudioFile& file, const WaveBin* bins, int binCount, int binFrames,
				   uint64_t f0, uint64_t f1, int channel, float& mn, float& mx) {
	mn = 0.f;
	mx = 0.f;
	if (!file.loaded() || file.channels() <= 0 || file.frames() == 0) {
		return;
	}
	const int chs = file.channels();
	channel = std::clamp(channel, 0, chs - 1);
	const uint64_t n = file.frames();
	f0 = std::min(f0, n);
	f1 = std::min(std::max(f1, f0 + 1), n);
	if (bins && binCount > 0 && binFrames > 1 && f1 - f0 >= static_cast<uint64_t>(binFrames)) {
		const uint64_t b0 = f0 / static_cast<uint64_t>(binFrames);
		uint64_t b1 =
			(f1 + static_cast<uint64_t>(binFrames) - 1) / static_cast<uint64_t>(binFrames);
		b1 = std::min(b1, static_cast<uint64_t>(binCount));
		bool any = false;
		for (uint64_t b = b0; b < b1; ++b) {
			const WaveBin& p =
				bins[b * static_cast<uint64_t>(chs) + static_cast<uint64_t>(channel)];
			if (!any) {
				mn = p.mn;
				mx = p.mx;
				any = true;
			} else {
				mn = std::min(mn, p.mn);
				mx = std::max(mx, p.mx);
			}
		}
		return;
	}
	const float* data = file.data();
	const uint64_t span = f1 - f0;
	const uint64_t step = span > 4096 ? span / 4096 : 1;
	mn = 1.f;
	mx = -1.f;
	for (uint64_t f = f0; f < f1; f += step) {
		const float s = data[f * static_cast<uint64_t>(chs) + static_cast<uint64_t>(channel)];
		mn = std::min(mn, s);
		mx = std::max(mx, s);
	}
	if (mn > mx) {
		mn = 0.f;
		mx = 0.f;
	}
}

} // namespace

void drawFileWaveform(ImDrawList* dl, const AudioFile& file, const WaveBin* bins, int binCount,
					  int binFrames, double viewStart, double viewFrames, float x, float y, float w,
					  float h) {
	if (!dl || w < 2.f || h < 4.f) {
		return;
	}
	const ImVec2 p0(x, y);
	const ImVec2 p1(x + w, y + h);
	dl->AddRectFilled(p0, p1, ImGui::GetColorU32(ImGuiCol_FrameBg));
	dl->AddRect(p0, p1, ImGui::GetColorU32(ImGuiCol_Border));
	if (!file.loaded() || file.channels() <= 0 || file.frames() == 0 || viewFrames <= 0.0) {
		return;
	}
	const int chs = file.channels();
	const uint64_t total = file.frames();
	const double span = std::min(viewFrames, static_cast<double>(total));
	const double start =
		std::clamp(viewStart, 0.0, std::max(0.0, static_cast<double>(total) - span));
	const float laneH = h / static_cast<float>(std::max(1, chs));
	const ImU32 cols[2] = {ImGui::GetColorU32(ImGuiCol_PlotLines),
						   ImGui::GetColorU32(ImGuiCol_PlotHistogram)};
	const double fpp = span / static_cast<double>(w);
	const ImU32 midCol = ImGui::GetColorU32(ImGuiCol_Border);
	const bool sampleMode = fpp <= 1.0;
	const float pps = static_cast<float>(1.0 / std::max(fpp, 1e-9));
	const float dotR = std::clamp(pps * 0.12f, 2.f, 4.f);
	const bool drawDots = sampleMode && pps >= 4.f;
	const float* data = file.data();

	dl->PushClipRect(p0, p1, true);
	const int widthPx = std::max(1, static_cast<int>(w));
	for (int c = 0; c < chs; ++c) {
		const float laneTop = y + static_cast<float>(c) * laneH;
		const float mid = laneTop + laneH * 0.5f;
		const float amp = std::max(1.f, laneH * 0.5f - 2.f);
		dl->AddLine(ImVec2(x, mid), ImVec2(x + w, mid), midCol);
		const ImU32 col = cols[c & 1];
		if (sampleMode) {
			const int64_t last = static_cast<int64_t>(total) - 1;
			int64_t i0 = static_cast<int64_t>(std::floor(start)) - 1;
			int64_t i1 = static_cast<int64_t>(std::ceil(start + span)) + 1;
			i0 = std::clamp(i0, int64_t{0}, last);
			i1 = std::clamp(i1, int64_t{0}, last);
			ImVec2 prev{};
			bool havePrev = false;
			for (int64_t i = i0; i <= i1; ++i) {
				const float sx = xAt(static_cast<double>(i), start, span, x, w);
				const float s = data[static_cast<uint64_t>(i) * static_cast<uint64_t>(chs) +
									 static_cast<uint64_t>(c)];
				const ImVec2 pt(sx, mid - s * amp);
				if (havePrev) {
					dl->AddLine(prev, pt, col, 1.5f);
				}
				if (drawDots) {
					dl->AddCircleFilled(pt, dotR, col);
				}
				prev = pt;
				havePrev = true;
			}
		} else {
			for (int px = 0; px < widthPx; ++px) {
				const uint64_t f0 = static_cast<uint64_t>(start + static_cast<double>(px) * fpp);
				const uint64_t f1 =
					static_cast<uint64_t>(start + static_cast<double>(px + 1) * fpp);
				float mn = 0.f;
				float mx = 0.f;
				columnExtrema(file, bins, binCount, binFrames, f0, std::max(f1, f0 + 1), c, mn, mx);
				const float y0 = mid - mx * amp;
				const float y1 = mid - mn * amp;
				dl->AddRectFilled(ImVec2(x + static_cast<float>(px), std::min(y0, y1)),
								  ImVec2(x + static_cast<float>(px) + 1.f, std::max(y0, y1) + 1.f),
								  col);
			}
		}
	}
	dl->PopClipRect();
}

void drawVu(ImDrawList* dl, float x, float y, float w, float h, float level) {
	dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), ImGui::GetColorU32(ImGuiCol_FrameBg));
	dl->AddRect(ImVec2(x, y), ImVec2(x + w, y + h), ImGui::GetColorU32(ImGuiCol_Border));
	const float g = std::clamp(level, 0.f, 1.f);
	const float fillH = (h - 2.f) * g;
	const ImU32 col = g > 0.9f ? ImGui::GetColorU32(ImGuiCol_PlotHistogram)
							   : ImGui::GetColorU32(ImGuiCol_PlotLines);
	dl->AddRectFilled(ImVec2(x + 1.f, y + h - 1.f - fillH), ImVec2(x + w - 1.f, y + h - 1.f), col);
}

} // namespace audio
} // namespace rigkit
