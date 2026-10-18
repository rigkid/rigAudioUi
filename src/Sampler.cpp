#include "Sampler.h"

#include "ClipPool.h"
#include "rigAudio.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <system_error>

#include <imgui.h>
#include <spdlog/spdlog.h>

namespace rigkit {
namespace audio {

namespace fs = std::filesystem;

void Sampler::setAudio(rigAudio* audio) {
	m_audio = audio;
}

void Sampler::setFolder(std::string folder) {
	m_folder = std::move(folder);
	m_nextIndex = nextClipIndex();
}

void Sampler::setClipPool(ClipPool* pool) {
	m_pool = pool;
}

int Sampler::nextClipIndex() const {
	int maxN = 0;
	if (m_folder.empty()) {
		return 1;
	}
	std::error_code ec;
	if (!fs::exists(m_folder, ec)) {
		return 1;
	}
	for (fs::directory_iterator it(m_folder, ec); it != fs::directory_iterator() && !ec; ++it) {
		if (!it->is_regular_file(ec)) {
			continue;
		}
		const std::string stem = it->path().stem().string();
		if (stem.rfind("clip-", 0) != 0) {
			continue;
		}
		try {
			const int n = std::stoi(stem.substr(5));
			if (n > maxN) {
				maxN = n;
			}
		} catch (...) {
		}
	}
	return maxN + 1;
}

void Sampler::pushHistory(const float* interleaved, size_t floats) {
	const int chs = std::max(1, m_channels);
	if (floats == 0 || chs <= 0) {
		return;
	}
	if (m_hist.size() != static_cast<size_t>(kLiveBins) * static_cast<size_t>(chs)) {
		m_hist.assign(static_cast<size_t>(kLiveBins) * static_cast<size_t>(chs), WaveBin{});
		m_histWrite = 0;
		m_histFill = 0;
		m_acc = 0;
	}
	const uint64_t frames = static_cast<uint64_t>(floats) / static_cast<uint64_t>(chs);
	for (uint64_t f = 0; f < frames; ++f) {
		WaveBin* bin = &m_hist[static_cast<size_t>(m_histWrite) * static_cast<size_t>(chs)];
		for (int c = 0; c < chs; ++c) {
			const float s = interleaved[static_cast<size_t>(f) * static_cast<size_t>(chs) +
										static_cast<size_t>(c)];
			if (m_acc == 0) {
				bin[c].mn = s;
				bin[c].mx = s;
			} else {
				bin[c].mn = std::min(bin[c].mn, s);
				bin[c].mx = std::max(bin[c].mx, s);
			}
		}
		if (++m_acc >= kBinFrames) {
			m_histWrite = (m_histWrite + 1) % kLiveBins;
			m_histFill = std::min(kLiveBins, m_histFill + 1);
			m_acc = 0;
		}
	}
}

bool Sampler::arm(bool on) {
	if (!m_audio) {
		m_status = "no audio pack";
		return false;
	}
	m_userOff = !on;
	if (!on) {
		if (m_recording) {
			stop();
		}
		m_audio->setMonitor(false);
		m_armed = false;
		m_status = "monitor off";
		return true;
	}
	if (m_armed && m_audio->monitor()) {
		return true;
	}
	if (!m_audio->setMonitor(true)) {
		m_armed = false;
		m_status = m_audio->lastError().empty() ? "couldn't open the input" : m_audio->lastError();
		return false;
	}
	m_channels = std::max(1, m_audio->captureChannels());
	m_rate = m_audio->captureSampleRate() > 0 ? m_audio->captureSampleRate() : 48000;
	m_armed = true;
	m_status = "listening";
	return true;
}

bool Sampler::record() {
	if (!m_armed) {
		m_status = "arm first";
		return false;
	}
	if (m_recording) {
		return true;
	}
	if (!m_audio) {
		m_status = "no audio pack";
		return false;
	}
	const int rate = m_rate > 0 ? m_rate : m_audio->captureSampleRate();
	const int chs = m_channels > 0 ? m_channels : std::max(1, m_audio->captureChannels());
	if (rate <= 0 || chs <= 0) {
		m_status = "no capture device";
		return false;
	}
	if (m_folder.empty()) {
		m_status = "no folder";
		return false;
	}
	std::error_code ec;
	fs::create_directories(m_folder, ec);
	if (m_nextIndex <= 0) {
		m_nextIndex = nextClipIndex();
	}
	const int n = m_nextIndex;
	const fs::path path = fs::path(m_folder) / ("clip-" + std::to_string(n) + ".wav");
	m_channels = chs;
	m_rate = rate;
	if (!m_wav.open(path.string(), chs, rate, WavFormat::Pcm16)) {
		m_status = "could not start record";
		spdlog::warn("[Sampler] {}", m_status);
		return false;
	}
	m_recording = true;
	m_recordSeconds = 0.f;
	m_recordFrames = 0;
	m_nextIndex = n + 1;
	m_status = "recording clip-" + std::to_string(n);
	return true;
}

bool Sampler::stop() {
	if (!m_recording) {
		return false;
	}
	if (m_audio) {
		pump();
	}
	const std::string path = m_wav.path();
	const uint64_t frames = m_wav.frames();
	m_wav.close();
	m_recording = false;
	m_recordSeconds = 0.f;
	m_recordFrames = 0;
	if (frames == 0) {
		std::error_code ec;
		fs::remove(path, ec);
		m_status = "nothing recorded";
		return false;
	}
	if (m_pool) {
		m_take = m_pool->add(path);
		m_takePath = path;
	}
	m_status = "saved " + fs::path(path).filename().string();
	return true;
}

int Sampler::resolveTake() const {
	if (!m_pool || m_takePath.empty()) {
		return -1;
	}
	const auto& clips = m_pool->clips();
	if (m_take >= 0 && m_take < static_cast<int>(clips.size()) &&
		clips[static_cast<size_t>(m_take)].path == m_takePath) {
		return m_take;
	}
	for (int i = 0; i < static_cast<int>(clips.size()); ++i) {
		if (clips[static_cast<size_t>(i)].path == m_takePath) {
			return i;
		}
	}
	return -1;
}

void Sampler::pump() {
	if (!m_audio) {
		return;
	}
	if (!m_armed && !m_userOff) {
		if (m_retry <= 0) {
			arm(true);
			m_retry = 45;
		} else {
			--m_retry;
		}
	}
	if (!m_armed) {
		return;
	}
	m_audio->takeMonitorChunk(m_chunk);
	if (m_chunk.empty()) {
		return;
	}
	if (m_channels <= 0) {
		m_channels = std::max(1, m_audio->captureChannels());
	}
	pushHistory(m_chunk.data(), m_chunk.size());
	if (!m_recording || !m_wav.isOpen()) {
		return;
	}
	m_wav.write(m_chunk.data(), m_chunk.size());
	const int chs = std::max(1, m_wav.channels());
	m_recordFrames += static_cast<uint64_t>(m_chunk.size()) / static_cast<uint64_t>(chs);
	const int rate = m_wav.sampleRate();
	if (rate > 0) {
		m_recordSeconds = static_cast<float>(m_recordFrames) / static_cast<float>(rate);
	}
}

void Sampler::drawLive() {
	constexpr float kMinH = 48.f;
	constexpr float kMaxH = 960.f;
	constexpr float kSplit = 6.f;
	m_liveH = std::clamp(m_liveH, kMinH, kMaxH);

	const int chs = std::max(1, m_channels > 0 ? m_channels : 1);
	int count = std::clamp(m_histFill, 0, kLiveBins);
	if (m_acc > 0 && count < kLiveBins) {
		++count;
	}
	const int fit = std::max(1, count);
	if (m_liveSpan <= 0) {
		m_liveSpan = fit;
	}
	m_liveSpan = std::clamp(m_liveSpan, 1, std::max(1, kLiveBins));
	const int span = std::min(m_liveSpan, fit);
	const int newest =
		(m_acc == 0 && m_histFill > 0) ? (m_histWrite + kLiveBins - 1) % kLiveBins : m_histWrite;
	const int maxShift = std::max(0, count - span);
	if (m_liveFollow) {
		m_liveShift = 0;
	}
	m_liveShift = std::clamp(m_liveShift, 0, maxShift);

	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted("Input");
	ImGui::SameLine();
	if (ImGui::SmallButton("-##live")) {
		m_liveSpan = std::min(kLiveBins, std::max(16, m_liveSpan * 5 / 4));
		m_liveFollow = true;
	}
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip("Zoom out");
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("+##live")) {
		m_liveSpan = std::max(16, m_liveSpan * 4 / 5);
		m_liveFollow = true;
	}
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip("Zoom in");
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("Fit##live")) {
		m_liveSpan = 0;
		m_liveFollow = true;
		m_liveShift = 0;
	}
	if (m_audio && !m_audio->deviceName().empty()) {
		ImGui::SameLine();
		ImGui::TextDisabled("%s", m_audio->deviceName().c_str());
	}

	const float waveW = std::max(64.f, ImGui::GetContentRegionAvail().x);
	const ImVec2 pos = ImGui::GetCursorScreenPos();
	ImGui::InvisibleButton("live", ImVec2(waveW, m_liveH),
						   ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
							   ImGuiButtonFlags_MouseButtonMiddle);
	const bool hovered = ImGui::IsItemHovered();
	const bool active = ImGui::IsItemActive();
	if (hovered || active) {
		ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
	}
	if (hovered && ImGui::GetIO().KeyCtrl && ImGui::GetIO().MouseWheel != 0.f) {
		if (ImGui::GetIO().MouseWheel > 0.f) {
			m_liveSpan = std::max(16, m_liveSpan * 4 / 5);
		} else {
			m_liveSpan = std::min(kLiveBins, std::max(16, m_liveSpan * 5 / 4));
		}
		m_liveFollow = true;
	}
	if (active && (ImGui::IsMouseDragging(ImGuiMouseButton_Right) ||
				   ImGui::IsMouseDragging(ImGuiMouseButton_Middle))) {
		const float binsPerPx = static_cast<float>(std::max(1, span)) / std::max(1.f, waveW);
		m_liveShift = std::clamp(
			m_liveShift + static_cast<int>(std::lround(ImGui::GetIO().MouseDelta.x * binsPerPx)), 0,
			maxShift);
		m_liveFollow = false;
	}

	ImDrawList* dl = ImGui::GetWindowDrawList();
	const ImVec2 p1(pos.x + waveW, pos.y + m_liveH);
	dl->AddRectFilled(pos, p1, ImGui::GetColorU32(ImGuiCol_FrameBg));
	dl->AddRect(pos, p1, ImGui::GetColorU32(ImGuiCol_Border));
	const bool have = m_hist.size() >= static_cast<size_t>(kLiveBins) *
										   static_cast<size_t>(std::max(1, m_channels)) &&
					  count > 0;
	if (have && waveW >= 2.f) {
		const int drawCh = std::max(1, m_channels);
		const float laneH = m_liveH / static_cast<float>(drawCh);
		const ImU32 cols[2] = {ImGui::GetColorU32(ImGuiCol_PlotLines),
							   ImGui::GetColorU32(ImGuiCol_PlotHistogram)};
		const ImU32 midCol = ImGui::GetColorU32(ImGuiCol_Border);
		const int widthPx = std::max(1, static_cast<int>(waveW));
		const int right = (newest - m_liveShift + kLiveBins) % kLiveBins;
		dl->PushClipRect(pos, p1, true);
		for (int c = 0; c < drawCh; ++c) {
			const float top = pos.y + static_cast<float>(c) * laneH;
			const float mid = top + laneH * 0.5f;
			const float amp = std::max(1.f, laneH * 0.5f - 2.f);
			dl->AddLine(ImVec2(pos.x, mid), ImVec2(pos.x + waveW, mid), midCol);
			const ImU32 col = m_recording ? IM_COL32(255, 96, 96, 230) : cols[c & 1];
			for (int px = 0; px < widthPx; ++px) {
				const int age = span <= 1 ? 0 : (px * (span - 1)) / std::max(1, widthPx - 1);
				const int idx = (right - (span - 1 - age) + kLiveBins * 2) % kLiveBins;
				const WaveBin& bin = m_hist[static_cast<size_t>(idx) * static_cast<size_t>(drawCh) +
											static_cast<size_t>(c)];
				const float y0 = mid - bin.mx * amp;
				const float y1 = mid - bin.mn * amp;
				dl->AddRectFilled(
					ImVec2(pos.x + static_cast<float>(px), std::min(y0, y1)),
					ImVec2(pos.x + static_cast<float>(px) + 1.f, std::max(y0, y1) + 1.f), col);
			}
		}
		dl->PopClipRect();
	} else {
		const char* hint = m_armed ? "Waiting for the input" : "Arm to listen";
		dl->AddText(ImVec2(pos.x + 8.f, pos.y + m_liveH * 0.5f - 8.f),
					ImGui::GetColorU32(ImGuiCol_TextDisabled), hint);
	}

	ImGui::InvisibleButton("liveSplit", ImVec2(waveW, kSplit));
	if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
		ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
	}
	if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
		m_liveH = std::clamp(m_liveH + ImGui::GetIO().MouseDelta.y, kMinH, kMaxH);
	}
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip("Drag to resize the waveform");
	}
	const ImVec2 s0 = ImGui::GetItemRectMin();
	const ImVec2 s1 = ImGui::GetItemRectMax();
	const float gripY = (s0.y + s1.y) * 0.5f;
	dl->AddRectFilled(ImVec2(s0.x + 8.f, gripY - 1.f), ImVec2(s1.x - 8.f, gripY + 1.f),
					  ImGui::GetColorU32(ImGuiCol_Border));

	m_take = resolveTake();
	if (m_take < 0) {
		m_takePath.clear();
		return;
	}
	ImGui::Separator();
	ImGui::TextDisabled("Take");
	Mixer* mixer = m_audio ? &m_audio->mixer() : nullptr;
	if (!drawClipLane(*m_pool, m_take, mixer, {}, true)) {
		m_take = -1;
		m_takePath.clear();
	}
}

void drawSampler(Sampler& sampler) {
	if (ImGui::Button(sampler.armed() ? "Disarm" : "Arm")) {
		sampler.arm(!sampler.armed());
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(!sampler.armed() || sampler.recording());
	if (ImGui::Button("Record")) {
		sampler.record();
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!sampler.recording());
	if (ImGui::Button("Stop")) {
		sampler.stop();
	}
	ImGui::EndDisabled();
	if (sampler.recording()) {
		ImGui::SameLine();
		ImGui::Text("REC  %.1f s", sampler.recordSeconds());
	} else if (sampler.armed()) {
		ImGui::SameLine();
		ImGui::TextDisabled("listening - hit Record");
	}
	if (!sampler.status().empty()) {
		ImGui::TextUnformatted(sampler.status().c_str());
	}
	sampler.drawLive();
}

} // namespace audio
} // namespace rigkit
