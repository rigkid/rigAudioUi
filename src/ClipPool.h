/**
 * @file
 * @brief Folder-backed pool of WAV clips with cached waveform peaks.
 */
#pragma once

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
	std::vector<float> peaks; ///< Per-bin peak amplitude, 0..1.
	std::shared_ptr<AudioFile> file;
};

/**
 * @brief WAV list rooted at a folder: rescan, add, rename, delete, preview.
 */
class ClipPool {
  public:
	static constexpr int kPeakBins = 256;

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

	/** @brief One-shot preview on `mixer`. Starts playback if the mixer is idle. */
	bool playPreview(Mixer& mixer, int index);
	void stopPreview(Mixer& mixer);

	const std::string& status() const { return m_status; }

  private:
	static void buildPeaks(ClipEntry& clip);
	static std::string stemOf(const std::string& path);

	std::string m_folder;
	std::vector<ClipEntry> m_clips;
	int m_selected = -1;
	int m_voiceId = -1;
	std::string m_status;
};

/**
 * @brief Draw a peak-binned waveform into `w` x `h` at `(x, y)`.
 */
void drawPeakWaveform(const std::vector<float>& peaks, float x, float y, float w, float h,
					  uint32_t col);

using ClipPoolExtraFn = std::function<void(ClipEntry& clip, int index)>;

/**
 * @brief ImGui list of clips: thumbnail, duration, preview, rename, delete.
 * @param extras Optional per-row widgets (slot spinner, etc.).
 */
void drawClipPool(ClipPool& pool, Mixer* mixer, const ClipPoolExtraFn& extras = {});

} // namespace audio
} // namespace rigkit
