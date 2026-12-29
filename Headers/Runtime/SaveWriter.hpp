#ifndef TILKY_ENGINE_SAVEWRITER_HPP
#define TILKY_ENGINE_SAVEWRITER_HPP

#include <cstddef>
#include <filesystem>
#include <functional>

// The thread that writes save files (SaveSystem's and GameSaves'), so turning
// a save into text and waiting for the disk never holds a frame up.
//
// Jobs run one at a time, in the order their files were first queued. A job
// for a file whose previous job hasn't started takes that one's place, so a
// script saving every frame can't fill the queue faster than the disk empties it.
namespace SaveWriter {
    // Runs `job` on the writer thread. It must own everything it uses.
    // `path` is the file it writes or deletes.
    void Queue(const std::filesystem::path& path, std::function<void()> job);

    // Waits until every queued job is done: before reading, deleting or
    // forgetting files a job may still be writing, and when a session ends.
    void Finish();

    // Puts `bytes` at `path`: a temporary file first, then over the old one,
    // so a crash mid-write leaves the old save or the new one, never half of
    // each. False if it can't, with the old file left as it was.
    bool ReplaceFile(const std::filesystem::path& path, const char* bytes, std::size_t size);
}

#endif //TILKY_ENGINE_SAVEWRITER_HPP
