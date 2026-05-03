#pragma once

#include "loc_cli_contract.h"
#include <iostream>
#include <string>
#include <vector>

namespace loc {

// Parse command line args into an AgentRequest.
// Returns true if parsing succeeded, false if args are invalid.
bool ParseAgentRequest(int argc, char* argv[], AgentRequest& out_request);

// Execute an agent request. Returns 0 on success, 1 on error.
// Outputs to std::cout in compact text or JSON depending on request.json.
int ExecuteAgentRequest(const AgentRequest& request);

// Execute an agent request, writing output to the provided stream.
int ExecuteAgentRequest(const AgentRequest& request, std::ostream& out);

// Main entry point for agent mode.
int RunAgentMode(int argc, char* argv[]);

} // namespace loc
