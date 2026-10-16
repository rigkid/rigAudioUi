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

void Sampler::pushRing(const float* interleaved, size_t floats) {
	if (floats == 0) {
		return;
	}
	if (m_ring.size() != static_cast<size_t>(kRingBins)) {
		m_ring.assign(static_cast<size_t>(kRingBins), 0.f);
		m_ringWrite = 0;
	}
	// One ring bin per ~256 stereo frames so the display scrolls at a readable rate.
	constexpr int kHop = 256 * 2;
	float peak = 0.f;
	int acc = 0;
	for (size_t i = 0; i < floats; ++i) {
		const float v = std::fabs(interleaved[i]);
		if (v > peak) {
			peak = v;
		}
		if (++acc >= kHop) {
			m_ring[static_cast<size_t>(m_ringWrite)] = peak;
			m_ringWrite = (m_ringWrite + 1) % kRingBins;
			peak = 0.f;
			acc = 0;
		}
	}
	if (acc > 0) {
		m_ring[static_cast<size_t>(m_ringWrite)] = peak;
		m_ringWrite = (m_ringWrite + 1) % kRingBins;
	}
}

bool Sampler::arm(bool on) {
	if (!m_audio) {
		m_status = "no audio pack";
		return false;
	}
	if (on == m_armed) {
		return true;
	}
	if (!on) {
		if (m_recording) {
			stop();
		}
		m_audio->mixer().setOutputTap(false);
		m_armed = false;
		m_status = "disarmed";
		return true;
	}
	if (!m_audio->mixer().running() && !m_audio->mixer().start()) {
		m_status = "no playback device";
		return false;
	}
	m_audio->mixer().setOutputTap(true);
	m_armed = true;
	m_ring.assign(static_cast<size_t>(kRingBins), 0.f);
	m_ringWrite = 0;
	m_status = "armed";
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
	const int rate = static_cast<int>(m_audio->mixer().sampleRate());
	if (rate <= 0) {
		m_status = "no playback device";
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
	if (!m_wav.open(path.string(), 2, rate, WavFormat::Pcm16)) {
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
		m_pool->add(path);
	}
	m_status = "saved " + fs::path(path).filename().string();
	return true;
}

void Sampler::pump() {
	if (!m_audio || !m_armed) {
		return;
	}
	m_audio->mixer().takeOutputTap(m_chunk);
	if (m_chunk.empty()) {
		return;
	}
	pushRing(m_chunk.data(), m_chunk.size());
	if (!m_recording || !m_wav.isOpen()) {
		return;
	}
	m_wav.write(m_chunk.data(), m_chunk.size());
	m_recordFrames += static_cast<uint64_t>(m_chunk.size()) / 2;
	const int rate = m_wav.sampleRate();
	if (rate > 0) {
		m_recordSeconds = static_cast<float>(m_recordFrames) / static_cast<float>(rate);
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
		ImGui::TextDisabled("armed — hit Record");
	}
	if (!sampler.status().empty()) {
		ImGui::TextUnformatted(sampler.status().c_str());
	}

	const ImVec2 pos = ImGui::GetCursorScreenPos();
	const float w = std::max(64.f, ImGui::GetContentRegionAvail().x);
	const float h = 96.f;
	ImGui::Dummy(ImVec2(w, h));
	ImDrawList* dl = ImGui::GetWindowDrawList();
	dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), IM_COL32(18, 18, 22, 255));
	const std::vector<float>& ring = sampler.ring();
	if (!ring.empty()) {
		std::vector<float> ordered(ring.size());
		const int n = static_cast<int>(ring.size());
		const int origin = sampler.ringWrite();
		for (int i = 0; i < n; ++i) {
			ordered[static_cast<size_t>(i)] = ring[static_cast<size_t>((origin + i) % n)];
		}
		drawPeakWaveform(ordered, pos.x + 2.f, pos.y + 2.f, w - 4.f, h - 4.f,
						 sampler.recording() ? IM_COL32(255, 90, 90, 230)
											 : IM_COL32(120, 220, 160, 220));
	}
	if (!sampler.armed()) {
		dl->AddText(ImVec2(pos.x + 8.f, pos.y + h * 0.5f - 8.f), IM_COL32(180, 180, 180, 200),
					"Arm to watch the output buffer");
	}
}

} // namespace audio
} // namespace rigkit
