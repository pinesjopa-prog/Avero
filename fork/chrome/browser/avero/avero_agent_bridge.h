// Avero — native, zero-overhead loopback MCP bridge for AI agents.
// Disabled by default: creates no threads or sockets until explicitly enabled
// in Avero Settings -> Browser -> AI Agent Bridge.
#ifndef CHROME_BROWSER_AVERO_AVERO_AGENT_BRIDGE_H_
#define CHROME_BROWSER_AVERO_AVERO_AGENT_BRIDGE_H_

#include <string>

#include "base/values.h"

class Profile;

namespace avero {

// Loads persisted bridge settings from the profile directory. Starts the
// loopback HTTP/1.1 server ONLY when `enabled` is true.
void InitAgentBridge(Profile* profile);

// Returns current bridge state & settings for the Settings UI.
base::DictValue ReadAgentBridgeDict(Profile* profile);

// Applies a JSON patch from the Settings UI (enabled, port, scope,
// regenerate_token, disconnect) and starts/stops the loopback server live.
base::DictValue UpdateAgentBridgeDict(Profile* profile,
                                      const std::string& json_body);

}  // namespace avero

#endif  // CHROME_BROWSER_AVERO_AVERO_AGENT_BRIDGE_H_
