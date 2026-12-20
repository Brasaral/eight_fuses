#pragma once
// Automatic update from the project's GitHub releases. On start the game asks
// GitHub for the latest release in the background; if it is newer, the title
// screen offers it. Installing downloads the executable for this system,
// checks it against the release's SHA256SUMS and asks the new file for its
// version (--expect-version), then puts it in place of the running one and
// restarts with the same arguments.
//
// Only release builds (EIGHTFUSES_UPDATE_REPO set by CMake) check; a
// development build never replaces itself.
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace md {

class Updater {
public:
    enum class State {
        Idle,       // nothing known (checking, or no newer version, or the check failed)
        Available,  // version() is newer than this build
        Working,    // downloading and checking
        Failed,     // message() says why; install() may be tried again
        Ready,      // the new executable is in place: restart()
    };

    // Starts the check; null if this build does not update itself.
    static std::unique_ptr<Updater> start(std::vector<std::string> args);
    ~Updater();

    State state() const;
    std::string version() const;  // the newer version, once Available
    std::string message() const;  // why it failed
    void install();               // in the background
    bool restart();               // starts the new executable; false if that failed

    // At startup: removes what an earlier update left behind (Windows keeps the
    // replaced executable as .old until it has exited).
    static void clean_up();

    struct Shared;

private:
    explicit Updater(std::vector<std::string> args);
    std::shared_ptr<Shared> s_;
    std::vector<std::string> args_;
};

// The running executable's path.
std::filesystem::path self_path();

}  // namespace md
