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
	clip.bins.clear();
	clip.viewStart = 0.0;
	clip.viewFrames = 0.0;
	clip.playhead = 0.0;
	clip.inPoint = 0;
	clip.outPoint = 0;
	if (!clip.file || clip.file->frames() == 0 || clip.file->channels() <= 0) {
		return;
	}
	const uint64_t frames = clip.file->frames();
	const int chs = clip.file->channels();
	const float* data = clip.file->data();
	const uint64_t binCount =
		(frames + static_cast<uint64_t>(kWaveBin) - 1) / static_cast<uint64_t>(kWaveBin);
	clip.bins.assign(static_cast<size_t>(binCount * static_cast<uint64_t>(chs)), WaveBin{});
	clip.viewFrames = static_cast<double>(frames);
	for (uint64_t f = 0; f < frames; ++f) {
		const float* frame = data + f * static_cast<uint64_t>(chs);
		float mx = 0.f;
		for (int c = 0; c < chs; ++c) {
			mx = std::max(mx, std::fabs(frame[c]));
		}
		int peakBin = static_cast<int>((f * static_cast<uint64_t>(kPeakBins)) / frames);
		if (peakBin >= kPeakBins) {
			peakBin = kPeakBins - 1;
		}
		clip.peaks[static_cast<size_t>(peakBin)] =
			std::max(clip.peaks[static_cast<size_t>(peakBin)], mx);

		const uint64_t b = f / static_cast<uint64_t>(kWaveBin);
		for (int c = 0; c < chs; ++c) {
			WaveBin& bin = clip.bins[static_cast<size_t>(b * static_cast<uint64_t>(chs) +
														 static_cast<uint64_t>(c))];
			const float s = frame[c];
			if (f % static_cast<uint64_t>(kWaveBin) == 0) {
				bin.mn = s;
				bin.mx = s;
			} else {
				bin.mn = std::min(bin.mn, s);
				bin.mx = std::max(bin.mx, s);
			}
		}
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
	m_playIndex = -1;
	m_drag = Drag::None;
	m_dragIndex = -1;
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
	if (m_playIndex == index) {
		m_playIndex = -1;
		m_voiceId = -1;
	} else if (m_playIndex > index) {
		--m_playIndex;
	}
	if (m_dragIndex == index) {
		m_drag = Drag::None;
		m_dragIndex = -1;
	} else if (m_dragIndex > index) {
		--m_dragIndex;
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

void ClipPool::clipBounds(const ClipEntry& clip, uint64_t& inFrame, uint64_t& outFrame) const {
	inFrame = 0;
	outFrame = 0;
	if (!clip.file || !clip.file->loaded()) {
		return;
	}
	const uint64_t n = clip.file->frames();
	inFrame = std::min(clip.inPoint, n);
	outFrame = clip.outPoint == 0 ? n : std::min(clip.outPoint, n);
	if (inFrame >= outFrame) {
		inFrame = 0;
		outFrame = n;
	}
}

void ClipPool::syncPreview(Mixer* mixer) {
	if (m_voiceId < 0 || m_playIndex < 0 || m_playIndex >= static_cast<int>(m_clips.size())) {
		return;
	}
	if (!mixer) {
		return;
	}
	const double pos = mixer->voicePosition(m_voiceId);
	if (pos < 0.0) {
		m_voiceId = -1;
		return;
	}
	m_clips[static_cast<size_t>(m_playIndex)].playhead = pos;
}

bool ClipPool::playFrom(Mixer& mixer, int index, double startFrame) {
	if (index < 0 || index >= static_cast<int>(m_clips.size())) {
		return false;
	}
	ClipEntry& clip = m_clips[static_cast<size_t>(index)];
	if (!clip.file || clip.file->frames() == 0) {
		return false;
	}
	if (m_voiceId >= 0) {
		mixer.stopVoice(m_voiceId);
		m_voiceId = -1;
	}
	if (!mixer.running() && !mixer.start()) {
		m_status = "no playback device";
		return false;
	}
	uint64_t inFrame = 0;
	uint64_t outFrame = 0;
	clipBounds(clip, inFrame, outFrame);
	if (inFrame >= outFrame) {
		return false;
	}
	Mixer::VoiceWindow win;
	win.gateFrame = static_cast<double>(inFrame);
	win.endFrame = static_cast<double>(outFrame);
	const double last = std::max(win.gateFrame, win.endFrame - 1.0);
	win.startFrame = std::clamp(startFrame, win.gateFrame, last);
	clip.speed = std::clamp(clip.speed, 0.25f, 4.f);
	m_voiceId = mixer.play(clip.file, 1.f, clip.speed, clip.loop, win);
	m_playIndex = index;
	m_selected = index;
	clip.playhead = win.startFrame;
	clip.follow = true;
	if (m_voiceId < 0) {
		m_status = "play failed";
		return false;
	}
	m_status = clip.loop ? "loop " + clip.name : "play " + clip.name;
	return true;
}

bool ClipPool::playPreview(Mixer& mixer, int index) {
	if (index < 0 || index >= static_cast<int>(m_clips.size())) {
		return false;
	}
	const ClipEntry& clip = m_clips[static_cast<size_t>(index)];
	uint64_t inFrame = 0;
	uint64_t outFrame = 0;
	clipBounds(clip, inFrame, outFrame);
	double start = clip.playhead;
	if (start < static_cast<double>(inFrame) || start >= static_cast<double>(outFrame)) {
		start = static_cast<double>(inFrame);
	}
	return playFrom(mixer, index, start);
}

void ClipPool::setSpeed(Mixer* mixer, int index, float speed) {
	if (index < 0 || index >= static_cast<int>(m_clips.size())) {
		return;
	}
	ClipEntry& clip = m_clips[static_cast<size_t>(index)];
	clip.speed = std::clamp(speed, 0.25f, 4.f);
	if (mixer && m_voiceId >= 0 && m_playIndex == index) {
		mixer->setVoicePitch(m_voiceId, clip.speed);
	}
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

namespace {

constexpr float kMinLaneH = 48.f;
constexpr float kMaxLaneH = 960.f;
constexpr float kSplitterH = 6.f;
constexpr double kMinViewFrames = 8.0;

void ensureView(ClipEntry& clip) {
	const double total =
		(clip.file && clip.file->loaded()) ? static_cast<double>(clip.file->frames()) : 0.0;
	if (total <= 0.0) {
		clip.viewStart = 0.0;
		clip.viewFrames = 1.0;
		return;
	}
	if (clip.viewFrames <= 0.0) {
		clip.viewFrames = total;
	}
	const double minView = std::min(kMinViewFrames, total);
	clip.viewFrames = std::clamp(clip.viewFrames, minView, total);
	clip.viewStart = std::clamp(clip.viewStart, 0.0, std::max(0.0, total - clip.viewFrames));
}

void zoomView(ClipEntry& clip, double factor, float rel) {
	if (!clip.file || clip.file->frames() == 0) {
		return;
	}
	ensureView(clip);
	const double total = static_cast<double>(clip.file->frames());
	const double minView = std::min(kMinViewFrames, total);
	rel = std::clamp(rel, 0.f, 1.f);
	const bool had =
		clip.playhead >= clip.viewStart && clip.playhead <= clip.viewStart + clip.viewFrames;
	const double pivot = clip.viewStart + static_cast<double>(rel) * clip.viewFrames;
	clip.viewFrames = std::clamp(clip.viewFrames * factor, minView, total);
	clip.viewStart = pivot - static_cast<double>(rel) * clip.viewFrames;
	clip.viewStart = std::clamp(clip.viewStart, 0.0, std::max(0.0, total - clip.viewFrames));
	const bool still =
		clip.playhead >= clip.viewStart && clip.playhead <= clip.viewStart + clip.viewFrames;
	if (had && !still) {
		clip.follow = false;
	}
}

void panView(ClipEntry& clip, double deltaFrames) {
	if (!clip.file || clip.file->frames() == 0) {
		return;
	}
	const double total = static_cast<double>(clip.file->frames());
	clip.viewStart =
		std::clamp(clip.viewStart + deltaFrames, 0.0, std::max(0.0, total - clip.viewFrames));
	clip.follow = false;
}

uint64_t frameAt(const ClipEntry& clip, float laneX, float laneW, float mouseX) {
	if (!clip.file || !clip.file->loaded() || laneW < 1.f) {
		return 0;
	}
	const float rel = std::clamp((mouseX - laneX) / laneW, 0.f, 1.f);
	const double frame = clip.viewStart + static_cast<double>(rel) * clip.viewFrames;
	const double last = static_cast<double>(clip.file->frames());
	return static_cast<uint64_t>(std::clamp(frame, 0.0, last));
}

void followPlayhead(ClipEntry& clip) {
	if (!clip.follow || !clip.file || clip.file->frames() == 0) {
		return;
	}
	const double total = static_cast<double>(clip.file->frames());
	const double end = clip.viewStart + clip.viewFrames;
	if (clip.playhead < clip.viewStart || clip.playhead > end) {
		revealFrame(clip.viewStart, clip.viewFrames, clip.playhead, total);
	}
}

void takeWheel(ClipEntry& clip, float originX, float laneW) {
	const ImGuiIO& io = ImGui::GetIO();
	if (io.KeyCtrl && io.MouseWheel != 0.f) {
		const float steps = std::clamp(std::fabs(io.MouseWheel), 1.f, 4.f);
		const double factor = io.MouseWheel > 0.f ? std::pow(0.8, steps) : std::pow(1.25, steps);
		const float rel = laneW > 1.f ? (io.MousePos.x - originX) / laneW : 0.5f;
		zoomView(clip, factor, rel);
		return;
	}
	float pan = io.MouseWheelH;
	if (io.KeyShift) {
		pan += io.MouseWheel;
	}
	if (pan != 0.f) {
		panView(clip, static_cast<double>(-pan) * clip.viewFrames * 0.15);
	}
}

} // namespace

void drawClipPool(ClipPool& pool, Mixer* mixer, const ClipPoolExtraFn& extras) {
	pool.syncPreview(mixer);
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
		if (i > 0) {
			ImGui::Separator();
		}
		if (!drawClipLane(pool, i, mixer, extras, true)) {
			break;
		}
	}
}

bool drawClipLane(ClipPool& pool, int index, Mixer* mixer, const ClipPoolExtraFn& extras,
				  bool tools) {
	if (index < 0 || index >= static_cast<int>(pool.clips().size())) {
		return true;
	}
	const int i = index;
	ClipEntry& clip = pool.clips()[static_cast<size_t>(i)];
	ImDrawList* dl = ImGui::GetWindowDrawList();
	const ImU32 flagLine = ImGui::GetColorU32(ImGuiCol_PlotHistogram);
	const ImU32 flagFill = ImGui::GetColorU32(ImGuiCol_PlotHistogram, 0.85f);
	const float semi = std::pow(2.f, 1.f / 12.f);
	ImGui::PushID(i);
	clip.laneH = std::clamp(clip.laneH, kMinLaneH, kMaxLaneH);
	ensureView(clip);
	const bool thisPlaying = pool.playing() && pool.m_playIndex == i;
	if (thisPlaying && pool.m_drag != ClipPool::Drag::Playhead) {
		followPlayhead(clip);
	}

	ImGui::TextUnformatted(clip.name.c_str());
	ImGui::SameLine();
	ImGui::TextDisabled("%s  %d Hz  %s", formatDuration(clip.seconds).c_str(), clip.sampleRate,
						layoutName(clip.channels));

	if (!mixer) {
		ImGui::BeginDisabled();
	}
	if (ImGui::SmallButton(thisPlaying ? "Stop" : "Play")) {
		if (mixer) {
			if (thisPlaying) {
				pool.stopPreview(*mixer);
			} else {
				pool.playPreview(*mixer, i);
			}
		}
	}
	if (!mixer) {
		ImGui::EndDisabled();
	}
	ImGui::SameLine();
	if (ImGui::Checkbox("Loop", &clip.loop) && thisPlaying && mixer) {
		pool.playFrom(*mixer, i, clip.playhead);
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("-")) {
		zoomView(clip, 1.25, 0.5f);
	}
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip("Zoom out");
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("+")) {
		zoomView(clip, 0.8, 0.5f);
	}
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip("Zoom in");
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("Fit")) {
		clip.viewStart = 0.0;
		clip.viewFrames = clip.file ? static_cast<double>(clip.file->frames()) : 1.0;
		clip.follow = true;
		ensureView(clip);
	}
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip("Fit the whole clip");
	}
	if (tools) {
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
			return false;
		}
		if (extras) {
			ImGui::SameLine();
			extras(clip, i);
		}
	}

	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted("Speed");
	ImGui::SameLine();
	if (ImGui::ArrowButton("##slower", ImGuiDir_Left)) {
		pool.setSpeed(mixer, i, clip.speed / semi);
	}
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip("One semitone slower");
	}
	ImGui::SameLine(0.f, 2.f);
	const float speedW = std::clamp(ImGui::GetContentRegionAvail().x - 150.f, 70.f, 160.f);
	ImGui::SetNextItemWidth(speedW);
	float speed = clip.speed;
	if (ImGui::SliderFloat("##speed", &speed, 0.25f, 4.f, "%.2fx")) {
		pool.setSpeed(mixer, i, speed);
	}
	ImGui::SameLine(0.f, 2.f);
	if (ImGui::ArrowButton("##faster", ImGuiDir_Right)) {
		pool.setSpeed(mixer, i, clip.speed * semi);
	}
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip("One semitone faster");
	}
	ImGui::SameLine();
	const int steps = static_cast<int>(
		std::lround(12.0 * std::log2(static_cast<double>(std::max(clip.speed, 1e-6f)))));
	ImGui::TextDisabled("%+d st", steps);

	const float waveW = std::max(64.f, ImGui::GetContentRegionAvail().x);
	const ImVec2 rulerPos = ImGui::GetCursorScreenPos();
	ImGui::InvisibleButton("ruler", ImVec2(waveW, kRulerH),
						   ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
							   ImGuiButtonFlags_MouseButtonMiddle);
	const bool rulerHovered = ImGui::IsItemHovered();
	const bool rulerActive = ImGui::IsItemActive();
	const bool rulerClick = ImGui::IsItemClicked(ImGuiMouseButton_Left);
	if (rulerHovered || rulerActive) {
		ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
		ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelX);
	}

	const ImVec2 wavePos = ImGui::GetCursorScreenPos();
	ImGui::InvisibleButton("wave", ImVec2(waveW, clip.laneH),
						   ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
							   ImGuiButtonFlags_MouseButtonMiddle);
	const bool waveHovered = ImGui::IsItemHovered();
	const bool waveActive = ImGui::IsItemActive();
	const bool waveClick = ImGui::IsItemClicked(ImGuiMouseButton_Left);
	const bool waveDouble = waveHovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
	if (waveHovered || waveActive) {
		ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
		ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelX);
	}

	if (clip.file && clip.file->frames() > 0) {
		if (waveHovered) {
			takeWheel(clip, wavePos.x, waveW);
		} else if (rulerHovered) {
			takeWheel(clip, rulerPos.x, waveW);
		}
		if (waveActive && (ImGui::IsMouseDragging(ImGuiMouseButton_Right) ||
						   ImGui::IsMouseDragging(ImGuiMouseButton_Middle))) {
			panView(clip, -static_cast<double>(ImGui::GetIO().MouseDelta.x) /
							  static_cast<double>(waveW) * clip.viewFrames);
		}
		const float mx = ImGui::GetIO().MousePos.x;
		const float my = ImGui::GetIO().MousePos.y;
		uint64_t inFrame = 0;
		uint64_t outFrame = 0;
		pool.clipBounds(clip, inFrame, outFrame);
		const float ix =
			xAt(static_cast<double>(inFrame), clip.viewStart, clip.viewFrames, rulerPos.x, waveW);
		const float ox =
			xAt(static_cast<double>(outFrame), clip.viewStart, clip.viewFrames, rulerPos.x, waveW);
		const float px = xAt(clip.playhead, clip.viewStart, clip.viewFrames, rulerPos.x, waveW);
		const bool inVis = ix >= rulerPos.x - 4.f && ix <= rulerPos.x + waveW + 4.f;
		const bool outVis = ox >= rulerPos.x - 4.f && ox <= rulerPos.x + waveW + 4.f;
		bool hitIn = inVis && hitFlagHead(mx, my, ix, rulerPos.y, true);
		bool hitOut = outVis && hitFlagHead(mx, my, ox, rulerPos.y, false);
		if (hitIn && hitOut) {
			if (std::fabs(mx - ox) < std::fabs(mx - ix)) {
				hitIn = false;
			} else {
				hitOut = false;
			}
		}
		const float phHit = playheadHintX(px, rulerPos.x, rulerPos.x + waveW);
		const bool phOff = px < rulerPos.x - 1.f || px > rulerPos.x + waveW + 1.f;
		const bool hitHead = hitPlayheadHandle(mx, my, phHit, rulerPos.y);
		if (rulerHovered && (hitIn || hitOut || hitHead)) {
			ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
		}
		if (rulerHovered && pool.m_drag == ClipPool::Drag::None) {
			ImGui::SetTooltip(
				"Drag I / O or the playhead. Alt-click resets a flag. Ctrl-wheel zooms.");
		}
		if (waveDouble && mixer) {
			pool.playFrom(*mixer, i, static_cast<double>(frameAt(clip, wavePos.x, waveW, mx)));
		} else if (waveClick) {
			pool.setSelected(i);
			clip.playhead = static_cast<double>(frameAt(clip, wavePos.x, waveW, mx));
			pool.m_drag = ClipPool::Drag::Playhead;
			pool.m_dragIndex = i;
			pool.m_dragWasPlaying = thisPlaying;
		} else if (rulerClick) {
			pool.setSelected(i);
			if (ImGui::GetIO().KeyAlt && hitIn) {
				clip.inPoint = 0;
				if (thisPlaying && mixer) {
					pool.playFrom(*mixer, i, clip.playhead);
				}
			} else if (ImGui::GetIO().KeyAlt && hitOut) {
				clip.outPoint = 0;
				if (thisPlaying && mixer) {
					pool.playFrom(*mixer, i, clip.playhead);
				}
			} else if (hitHead && phOff) {
				const double total = static_cast<double>(clip.file->frames());
				revealFrame(clip.viewStart, clip.viewFrames, clip.playhead, total);
				clip.follow = true;
			} else if (hitHead || hitIn || hitOut) {
				pool.m_dragIndex = i;
				pool.m_dragWasPlaying = thisPlaying;
				if (hitIn) {
					pool.m_drag = ClipPool::Drag::In;
				} else if (hitOut) {
					pool.m_drag = ClipPool::Drag::Out;
				} else {
					pool.m_drag = ClipPool::Drag::Playhead;
					clip.playhead = static_cast<double>(frameAt(clip, rulerPos.x, waveW, mx));
				}
			} else {
				clip.playhead = static_cast<double>(frameAt(clip, rulerPos.x, waveW, mx));
				pool.m_drag = ClipPool::Drag::Playhead;
				pool.m_dragIndex = i;
				pool.m_dragWasPlaying = thisPlaying;
			}
		}
		if (pool.m_dragIndex == i && pool.m_drag != ClipPool::Drag::None &&
			ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
			const uint64_t f = frameAt(clip, rulerPos.x, waveW, mx);
			pool.clipBounds(clip, inFrame, outFrame);
			if (pool.m_drag == ClipPool::Drag::Playhead) {
				clip.playhead = static_cast<double>(f);
				clip.follow = false;
				ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
			} else if (pool.m_drag == ClipPool::Drag::In) {
				clip.inPoint = std::min(f, outFrame > 0 ? outFrame - 1 : 0);
				ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
			} else if (pool.m_drag == ClipPool::Drag::Out) {
				const uint64_t n = clip.file->frames();
				const uint64_t next = std::max(f, inFrame + 1);
				clip.outPoint = next >= n ? 0 : next;
				ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
			}
		}
		if (pool.m_dragIndex == i && pool.m_drag != ClipPool::Drag::None &&
			ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
			if (pool.m_dragWasPlaying && mixer) {
				pool.playFrom(*mixer, i, clip.playhead);
			}
			pool.m_drag = ClipPool::Drag::None;
			pool.m_dragIndex = -1;
			pool.m_dragWasPlaying = false;
		}
	}

	dl->AddRectFilled(rulerPos, ImVec2(rulerPos.x + waveW, rulerPos.y + kRulerH),
					  ImGui::GetColorU32(ImGuiCol_FrameBg));
	if (clip.file && clip.file->sampleRate() > 0 && clip.viewFrames > 0.0) {
		drawTimeRuler(dl, rulerPos.x, rulerPos.y, waveW, kRulerH, clip.viewStart, clip.viewFrames,
					  static_cast<double>(clip.file->sampleRate()));
	}
	if (clip.file && clip.file->loaded()) {
		const int binCount =
			clip.channels > 0
				? static_cast<int>(clip.bins.size() / static_cast<size_t>(clip.channels))
				: 0;
		drawFileWaveform(dl, *clip.file, clip.bins.empty() ? nullptr : clip.bins.data(), binCount,
						 ClipPool::kWaveBin, clip.viewStart, clip.viewFrames, wavePos.x, wavePos.y,
						 waveW, clip.laneH);
		uint64_t inFrame = 0;
		uint64_t outFrame = 0;
		pool.clipBounds(clip, inFrame, outFrame);
		const float ix =
			xAt(static_cast<double>(inFrame), clip.viewStart, clip.viewFrames, wavePos.x, waveW);
		const float ox =
			xAt(static_cast<double>(outFrame), clip.viewStart, clip.viewFrames, wavePos.x, waveW);
		const float px = xAt(clip.playhead, clip.viewStart, clip.viewFrames, wavePos.x, waveW);
		const float rix =
			xAt(static_cast<double>(inFrame), clip.viewStart, clip.viewFrames, rulerPos.x, waveW);
		const float rox =
			xAt(static_cast<double>(outFrame), clip.viewStart, clip.viewFrames, rulerPos.x, waveW);
		const float rpx = xAt(clip.playhead, clip.viewStart, clip.viewFrames, rulerPos.x, waveW);
		const ImU32 shade = ImGui::GetColorU32(ImGuiCol_WindowBg, 0.55f);
		if (ix > wavePos.x) {
			dl->AddRectFilled(
				wavePos, ImVec2(std::min(ix, wavePos.x + waveW), wavePos.y + clip.laneH), shade);
		}
		if (ox < wavePos.x + waveW) {
			dl->AddRectFilled(ImVec2(std::max(ox, wavePos.x), wavePos.y),
							  ImVec2(wavePos.x + waveW, wavePos.y + clip.laneH), shade);
		}
		if (clip.loop) {
			const float a = std::clamp(ix, wavePos.x, wavePos.x + waveW);
			const float b = std::clamp(ox, wavePos.x, wavePos.x + waveW);
			if (b > a) {
				dl->AddRectFilled(ImVec2(a, wavePos.y), ImVec2(b, wavePos.y + clip.laneH),
								  ImGui::GetColorU32(ImGuiCol_PlotHistogram, 0.18f));
			}
		}
		if (ix >= wavePos.x && ix <= wavePos.x + waveW) {
			dl->AddLine(ImVec2(ix, wavePos.y), ImVec2(ix, wavePos.y + clip.laneH), flagLine);
		}
		if (ox >= wavePos.x && ox <= wavePos.x + waveW) {
			dl->AddLine(ImVec2(ox, wavePos.y), ImVec2(ox, wavePos.y + clip.laneH), flagLine);
		}
		drawPlayheadLine(dl, px, wavePos.x, wavePos.x + waveW, wavePos.y, wavePos.y + clip.laneH,
						 playheadCol());
		if (rix >= rulerPos.x - 2.f && rix <= rulerPos.x + waveW + 2.f) {
			drawStartFlag(dl, rix, rulerPos.y, rulerPos.y + kRulerH, flagLine, flagFill);
		}
		if (rox >= rulerPos.x - 2.f && rox <= rulerPos.x + waveW + 2.f) {
			drawEndFlag(dl, rox, rulerPos.y, rulerPos.y + kRulerH, flagLine, flagFill);
		}
		if (rpx >= rulerPos.x - 1.f && rpx <= rulerPos.x + waveW + 1.f) {
			drawPlayhead(dl, rpx, rulerPos.y, rulerPos.y + kRulerH, playheadCol());
		} else {
			drawPlayheadHint(dl, rpx, rulerPos.x, rulerPos.x + waveW, rulerPos.y, playheadCol());
		}
	} else {
		dl->AddRectFilled(wavePos, ImVec2(wavePos.x + waveW, wavePos.y + clip.laneH),
						  ImGui::GetColorU32(ImGuiCol_FrameBg));
	}

	ImGui::InvisibleButton("split", ImVec2(waveW, kSplitterH));
	if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
		ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
	}
	if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
		clip.laneH = std::clamp(clip.laneH + ImGui::GetIO().MouseDelta.y, kMinLaneH, kMaxLaneH);
	}
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip("Drag to resize the waveform");
	}
	const ImVec2 s0 = ImGui::GetItemRectMin();
	const ImVec2 s1 = ImGui::GetItemRectMax();
	const float gripY = (s0.y + s1.y) * 0.5f;
	dl->AddRectFilled(ImVec2(s0.x + 8.f, gripY - 1.f), ImVec2(s1.x - 8.f, gripY + 1.f),
					  ImGui::GetColorU32(ImGuiCol_Border));

	uint64_t inFrame = 0;
	uint64_t outFrame = 0;
	pool.clipBounds(clip, inFrame, outFrame);
	const double rate = clip.sampleRate > 0 ? static_cast<double>(clip.sampleRate) : 44100.0;
	const std::string inText = formatExact(static_cast<double>(inFrame) / rate);
	const std::string outText = formatExact(static_cast<double>(outFrame) / rate);
	ImGui::TextDisabled("I %s    O %s", inText.c_str(), outText.c_str());

	if (ImGui::BeginPopup("##clip.rename")) {
		static char buf[128];
		if (ImGui::IsWindowAppearing()) {
			std::snprintf(buf, sizeof(buf), "%s", clip.name.c_str());
		}
		ImGui::SetNextItemWidth(220.f);
		if (ImGui::InputText("##name", buf, sizeof(buf), ImGuiInputTextFlags_EnterReturnsTrue)) {
			pool.rename(i, buf);
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
	ImGui::PopID();
	return true;
}

} // namespace audio
} // namespace rigkit
