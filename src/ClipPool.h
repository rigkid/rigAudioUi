/**
 * @file
 * @brief Folder-backed pool of WAV clips with cached waveform peaks.
 */
#pragma once

#include "AudioDraw.h"
#include "file/AudioFile.h"
#include "mixer/Mixer.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace rigkit {
namespace audio {

/**
 * @brief One clip on disk, decoded for preview and thumbnail drawing.
 */
struct ClipEntry {
	std::string path;
	std::string name; ///< Stem of the file name (editable).
	float seconds = 0.f;
	int channels = 0;
	int sampleRate = 0;
	std::vector<float> peaks;  ///< Per-bin peak amplitude, 0..1. Thumbnail only.
	std::vector<WaveBin> bins; ///< Min/max overview, `ClipPool::kWaveBin` frames, interleaved.
	std::shared_ptr<AudioFile> file;
	float laneH = 120.f;	 ///< Waveform height. Drag the bar under the wave.
	double viewStart = 0.0;	 ///< First visible frame.
	double viewFrames = 0.0; ///< Visible span. 0 fits the file.
	uint64_t inPoint = 0;	 ///< Playback start, in frames.
	uint64_t outPoint = 0;	 ///< Playback end. 0 means the last frame.
	bool loop = false;		 ///< Wrap from out back to in.
	float speed = 1.f;		 ///< Playback speed. 1 is native.
	double playhead = 0.0;	 ///< Read head in frames.
	bool follow = true;		 ///< Keep a moving playhead inside the view.
};

using ClipPoolExtraFn = std::function<void(ClipEntry& clip, int index)>;

/**
 * @brief WAV list rooted at a folder: rescan, add, rename, delete, preview.
 */
class ClipPool {
	friend void drawClipPool(ClipPool& pool, Mixer* mixer, const ClipPoolExtraFn& extras);
	friend bool drawClipLane(ClipPool& pool, int index, Mixer* mixer, const ClipPoolExtraFn& extras,
							 bool tools);

  public:
	static constexpr int kPeakBins = 256;
	static constexpr int kWaveBin = 1024;

	void setFolder(std::string folder);
	const std::string& folder() const { return m_folder; }

	/** @brief Load every `.wav` in the folder (replaces the in-memory list). */
	void rescan();

	/** @brief Decode `path` and append. Returns the new index, or -1. */
	int add(const std::string& path);
	bool remove(int index, bool deleteFile = true);
	/** @brief Rename the stem (keeps `.wav` in the same folder). */
	bool rename(int index, const std::string& newName);

	std::vector<ClipEntry>& clips() { return m_clips; }
	const std::vector<ClipEntry>& clips() const { return m_clips; }

	int selected() const { return m_selected; }
	void setSelected(int index);

	int previewVoice() const { return m_voiceId; }
	bool playing() const { return m_voiceId >= 0; }

	/**
	 * @brief Preview the in/out window from the playhead.
	 * @details Honors `loop` and `speed`. Starts the mixer when it is idle.
	 */
	bool playPreview(Mixer& mixer, int index);
	/** @brief Start at `startFrame`, clamped into the in/out window. */
	bool playFrom(Mixer& mixer, int index, double startFrame);
	/** @brief Store playback speed and apply it when this clip is previewing. */
	void setSpeed(Mixer* mixer, int index, float speed);
	void stopPreview(Mixer& mixer);
	int playingIndex() const { return m_playIndex; }

	const std::string& status() const { return m_status; }

  private:
	static void buildPeaks(ClipEntry& clip);
	static std::string stemOf(const std::string& path);
	void clipBounds(const ClipEntry& clip, uint64_t& inFrame, uint64_t& outFrame) const;
	void syncPreview(Mixer* mixer);

	enum class Drag { None, In, Out, Playhead };

	std::string m_folder;
	std::vector<ClipEntry> m_clips;
	int m_selected = -1;
	int m_voiceId = -1;
	int m_playIndex = -1;
	Drag m_drag = Drag::None;
	int m_dragIndex = -1;
	bool m_dragWasPlaying = false;
	std::string m_status;
};

/**
 * @brief Draw a peak-binned waveform into `w` x `h` at `(x, y)`.
 */
void drawPeakWaveform(const std::vector<float>& peaks, float x, float y, float w, float h,
					  uint32_t col);

/**
 * @brief Clip list with a lane editor on each file.
 * @details Drag the bar under a waveform to change its height. Ctrl+wheel zooms
 * at the cursor; Shift+wheel or a right-drag pans. Drag the I and O flags to
 * set the playback window (Alt+click resets a flag). Loop wraps that window.
 * Speed is a multiplier, with semitone steps.
 * @param extras Optional widgets on the transport row.
 */
void drawClipPool(ClipPool& pool, Mixer* mixer, const ClipPoolExtraFn& extras = {});

/**
 * @brief One clip lane: height, zoom, in/out, loop, speed, play.
 * @param tools Rename and Delete. Off for a host that owns the row chrome.
 * @return False when the clip was deleted (stop iterating).
 */
bool drawClipLane(ClipPool& pool, int index, Mixer* mixer, const ClipPoolExtraFn& extras = {},
				  bool tools = true);

} // namespace audio
} // namespace rigkit
