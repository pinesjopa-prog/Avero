// Avero — native loopback client for Avero Music Bridge API (v1).
// Reads %LOCALAPPDATA%\Avero\music-bridge.json and communicates strictly
// over 127.0.0.1 with X-Avero-Token on a background ThreadPool.
#ifndef CHROME_BROWSER_AVERO_AVERO_MUSIC_BRIDGE_H_
#define CHROME_BROWSER_AVERO_AVERO_MUSIC_BRIDGE_H_

#include <cstdint>
#include <string>

#include "base/functional/callback.h"

class Profile;

namespace avero {

// Starts the 1-second audio-activity watcher for Smart Pause.
void InitMusicBridge(Profile* profile, bool smart_pause_enabled);

// Enables or disables Smart Pause live without restarting Avero.
void SetMusicSmartPauseEnabled(bool enabled);

// Asynchronously fetches GET /v1/state (plus cached cover data URL).
void FetchMusicStateAsync(base::OnceCallback<void(std::string json)> cb);

// Asynchronously sends POST /v1/control for an allow-listed action
// (play, pause, toggle, next, prev, like, focus).
void SendMusicControlAsync(const std::string& action,
                           base::OnceCallback<void(std::string json)> cb);

// Asynchronously sends POST /v1/seek with target position in milliseconds.
void SendMusicSeekAsync(uint64_t position_ms,
                        base::OnceCallback<void(std::string json)> cb);

}  // namespace avero

#endif  // CHROME_BROWSER_AVERO_AVERO_MUSIC_BRIDGE_H_
