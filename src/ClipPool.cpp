#include "ClipPool.h"

#include "AudioDraw.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <system_error>

#include <imgui.h>
#include <spdlog/spdlog.h>

namespace rigkit {
namespace audio {

namespace fs = std::filesystem;

std::string ClipPool::stemOf(const std::string& path) {
	return fs::path(path).stem().string();
}

void ClipPool::buildPeaks(ClipEntry& clip) {
	clip.peaks.assign(static_cast<size_t>(kPeakBins), 0.f);
	if (!clip.file || clip.file->frames() == 0 || clip.file->channels() <= 0) {
		return;
	}
	const uint64_t frames = clip.file->frames();
	const int chs = clip.file->channels();
	const float* data = clip.file->data();
	for (int b = 0; b < kPeakBins; ++b) {
		const uint64_t a = frames * static_cast<uint64_t>(b) / static_cast<uint64_t>(kPeakBins);
		const uint64_t z = frames * static_cast<uint64_t>(b + 1) / static_cast<uint64_t>(kPeakBins);
		float mx = 0.f;
		for (uint64_t f = a; f < z; ++f) {
			const float* frame = data + f * static_cast<uint64_t>(chs);
			for (int c = 0; c < chs; ++c) {
				const float v = std::fabs(frame[c]);
				if (v > mx) {
					mx = v;
				}
			}
		}
		clip.peaks[static_cast<size_t>(b)] = mx;
	}
}

void ClipPool::setFolder(std::string folder) {
	m_folder = std::move(folder);
}

void ClipPool::setSelected(int index) {
	if (index < 0 || index >= static_cast<int>(m_clips.size())) {
		m_selected = m_clips.empty() ? -1 : 0;
		return;
	}
	m_selected = index;
}

void ClipPool::rescan() {
	m_clips.clear();
	m_selected = -1;
	m_voiceId = -1;
	if (m_folder.empty()) {
		m_status = "no folder";
		return;
	}
	std::error_code ec;
	fs::create_directories(m_folder, ec);
	if (!fs::exists(m_folder, ec)) {
		m_status = "folder missing";
		return;
	}
	std::vector<fs::path> files;
	for (fs::directory_iterator it(m_folder, ec); it != fs::directory_iterator() && !ec; ++it) {
		if (!it->is_regular_file(ec)) {
			continue;
		}
		std::string ext = it->path().extension().string();
		std::transform(ext.begin(), ext.end(), ext.begin(),
					   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		if (ext == ".wav") {
			files.push_back(it->path());
		}
	}
	std::sort(files.begin(), files.end());
	for (const auto& p : files) {
		add(p.string());
	}
	if (!m_clips.empty()) {
		m_selected = 0;
	}
	m_status = std::to_string(m_clips.size()) + " clip(s)";
}

int ClipPool::add(const std::string& path) {
	auto file = std::make_shared<AudioFile>();
	if (!file->load(path)) {
		m_status = "could not load " + fs::path(path).filename().string();
		spdlog::warn("[ClipPool] {}", m_status);
		return -1;
	}
	ClipEntry clip;
	clip.path = path;
	clip.name = stemOf(path);
	clip.seconds = file->seconds();
	clip.channels = file->channels();
	clip.sampleRate = file->sampleRate();
	clip.file = std::move(file);
	buildPeaks(clip);
	m_clips.push_back(std::move(clip));
	m_selected = static_cast<int>(m_clips.size()) - 1;
	m_status = "added " + m_clips.back().name;
	return m_selected;
}

bool ClipPool::remove(int index, bool deleteFile) {
	if (index < 0 || index >= static_cast<int>(m_clips.size())) {
		return false;
	}
	if (m_voiceId >= 0) {
		m_voiceId = -1;
	}
	const std::string path = m_clips[static_cast<size_t>(index)].path;
	m_clips.erase(m_clips.begin() + index);
	if (deleteFile && !path.empty()) {
		std::error_code ec;
		fs::remove(path, ec);
	}
	if (m_selected >= static_cast<int>(m_clips.size())) {
		m_selected = static_cast<int>(m_clips.size()) - 1;
	}
	m_status = "removed";
	return true;
}

bool ClipPool::rename(int index, const std::string& newName) {
	if (index < 0 || index >= static_cast<int>(m_clips.size()) || newName.empty()) {
		return false;
	}
	ClipEntry& clip = m_clips[static_cast<size_t>(index)];
	const fs::path src(clip.path);
	fs::path dest = src.parent_path() / (newName + src.extension().string());
	if (dest == src) {
		clip.name = newName;
		return true;
	}
	std::error_code ec;
	if (fs::exists(dest, ec)) {
		m_status = "name already used";
		return false;
	}
	fs::rename(src, dest, ec);
	if (ec) {
		m_status = "rename failed";
		return false;
	}
	clip.path = dest.string();
	clip.name = newName;
	if (clip.file) {
		clip.file->setPath(clip.path);
	}
	m_status = "renamed";
	return true;
}

bool ClipPool::playPreview(Mixer& mixer, int index) {
	if (index < 0 || index >= static_cast<int>(m_clips.size())) {
		return false;
	}
	ClipEntry& clip = m_clips[static_cast<size_t>(index)];
	if (!clip.file || clip.file->frames() == 0) {
		return false;
	}
	if (!mixer.running() && !mixer.start()) {
		m_status = "no playback device";
		return false;
	}
	if (m_voiceId >= 0) {
		mixer.stopVoice(m_voiceId);
		m_voiceId = -1;
	}
	m_voiceId = mixer.play(clip.file, 1.f, 1.f, false, 0.0);
	m_selected = index;
	m_status = m_voiceId >= 0 ? "preview " + clip.name : "preview failed";
	return m_voiceId >= 0;
}

void ClipPool::stopPreview(Mixer& mixer) {
	if (m_voiceId >= 0) {
		mixer.stopVoice(m_voiceId);
		m_voiceId = -1;
	}
}

void drawPeakWaveform(const std::vector<float>& peaks, float x, float y, float w, float h,
					  uint32_t col) {
	ImDrawList* dl = ImGui::GetWindowDrawList();
	if (peaks.empty() || w <= 1.f || h <= 1.f) {
		return;
	}
	const float mid = y + h * 0.5f;
	const float amp = h * 0.48f;
	const int n = static_cast<int>(peaks.size());
	const int cols = std::max(1, static_cast<int>(w));
	for (int i = 0; i < cols; ++i) {
		const int bin = n <= 1 ? 0 : (i * (n - 1)) / std::max(1, cols - 1);
		const float p = std::clamp(peaks[static_cast<size_t>(bin)], 0.f, 1.f);
		const float px = x + static_cast<float>(i);
		dl->AddLine(ImVec2(px, mid - p * amp), ImVec2(px, mid + p * amp), col);
	}
	dl->AddLine(ImVec2(x, mid), ImVec2(x + w, mid), (col & 0x00FFFFFF) | 0x33000000);
}

void drawClipPool(ClipPool& pool, Mixer* mixer, const ClipPoolExtraFn& extras) {
	if (ImGui::Button("Rescan")) {
		if (mixer) {
			pool.stopPreview(*mixer);
		}
		pool.rescan();
	}
	ImGui::SameLine();
	ImGui::TextWrapped("%s", pool.folder().c_str());
	if (!pool.status().empty()) {
		ImGui::TextDisabled("%s", pool.status().c_str());
	}

	if (pool.clips().empty()) {
		ImGui::TextDisabled("No clips in this folder.");
		return;
	}

	for (int i = 0; i < static_cast<int>(pool.clips().size()); ++i) {
		ClipEntry& clip = pool.clips()[static_cast<size_t>(i)];
		ImGui::PushID(i);
		const bool sel = pool.selected() == i;
		if (ImGui::Selectable("##row", sel, ImGuiSelectableFlags_AllowOverlap,
							  ImVec2(0.f, 48.f))) {
			pool.setSelected(i);
		}
		const ImVec2 p = ImGui::GetItemRectMin();
		const ImVec2 q = ImGui::GetItemRectMax();
		const float waveW = std::max(80.f, (q.x - p.x) * 0.45f);
		drawPeakWaveform(clip.peaks, p.x + 4.f, p.y + 4.f, waveW, q.y - p.y - 8.f,
						 IM_COL32(180, 220, 255, 220));
		ImGui::SetCursorScreenPos(ImVec2(p.x + waveW + 12.f, p.y + 6.f));
		ImGui::TextUnformatted(clip.name.c_str());
		ImGui::SetCursorScreenPos(ImVec2(p.x + waveW + 12.f, p.y + 24.f));
		ImGui::TextDisabled("%s  %d Hz  %s", formatDuration(clip.seconds).c_str(), clip.sampleRate,
							layoutName(clip.channels));

		ImGui::SetCursorScreenPos(ImVec2(q.x - 168.f, p.y + 10.f));
		if (mixer) {
			if (ImGui::SmallButton(pool.playing() && sel ? "Stop" : "Play")) {
				if (pool.playing() && sel) {
					pool.stopPreview(*mixer);
				} else {
					pool.playPreview(*mixer, i);
				}
			}
			ImGui::SameLine();
		}
		if (ImGui::SmallButton("Rename")) {
			ImGui::OpenPopup("##clip.rename");
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Delete")) {
			if (mixer) {
				pool.stopPreview(*mixer);
			}
			pool.remove(i, true);
			ImGui::PopID();
			break;
		}
		if (extras) {
			ImGui::SameLine();
			extras(clip, i);
		}
		if (ImGui::BeginPopup("##clip.rename")) {
			static char buf[128];
			if (ImGui::IsWindowAppearing()) {
				std::snprintf(buf, sizeof(buf), "%s", clip.name.c_str());
			}
			ImGui::SetNextItemWidth(220.f);
			if (ImGui::InputText("##name", buf, sizeof(buf),
								 ImGuiInputTextFlags_EnterReturnsTrue)) {
				pool.rename(i, buf);
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
		ImGui::PopID();
	}
}

} // namespace audio
} // namespace rigkit
