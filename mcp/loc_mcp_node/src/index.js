#!/usr/bin/env node

/**
 * MCP server for LOC — Live Codebase Access Layer.
 *
 * This server wraps the LOC CLI tool's `--agent:*` commands as MCP tools
 * for AI agents. It communicates over stdio using the MCP (Model Context
 * Protocol) JSON-RPC transport.
 *
 * Usage:
 *   node src/index.js
 *
 * Claude Desktop config:
 *   {
 *     "mcpServers": {
 *       "loc": {
 *         "command": "node",
 *         "args": ["path/to/mcp/loc_mcp_node/src/index.js"]
 *       }
 *     }
 *   }
 */

import { Server } from "@modelcontextprotocol/sdk/server/index.js";
import { StdioServerTransport } from "@modelcontextprotocol/sdk/server/stdio.js";
import {
  CallToolRequestSchema,
  ListToolsRequestSchema,
} from "@modelcontextprotocol/sdk/types.js";
import { execFileSync } from "child_process";
import { existsSync, accessSync, X_OK } from "fs";
import { resolve, dirname } from "path";
import { fileURLToPath } from "url";
import { cwd, env, exit } from "process";

// ---------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------

const SERVER_NAME = "loc-mcp";
const SERVER_VERSION = "0.1.0";
const LOC_TIMEOUT_MS = 30000;

// ---------------------------------------------------------------------------
// LOC binary locator
// ---------------------------------------------------------------------------

const __filename = fileURLToPath(import.meta.url);
const __dirname = dirname(__filename);

/**
 * Find the `loc` binary on this system.
 */
function findLocBinary() {
  // 1. Environment variable
  if (env.LOC_BINARY) {
    if (existsSync(env.LOC_BINARY)) {
      accessSync(env.LOC_BINARY, X_OK);
      return env.LOC_BINARY;
    }
  }

  // 2. Common locations relative to this script
  const candidates = [
    resolve(__dirname, "..", "..", "..", "loc.exe"),      // dev
    resolve(__dirname, "..", "..", "..", "loc"),           // dev (Linux)
    resolve(__dirname, "..", "..", "loc.exe"),
    resolve(__dirname, "..", "..", "loc"),
  ];
  for (const p of candidates) {
    if (existsSync(p)) {
      accessSync(p, X_OK);
      return p;
    }
  }

  // 3. PATH
  const pathDirs = (env.PATH || "").split(/[;:]/);
  for (const dir of pathDirs) {
    for (const name of ["loc.exe", "loc"]) {
      const p = resolve(dir, name);
      if (existsSync(p)) {
        accessSync(p, X_OK);
        return p;
      }
    }
  }

  throw new Error(
    "Could not find 'loc' binary. Set LOC_BINARY env var or ensure loc is on PATH."
  );
}

/**
 * Get the project root for LOC operations.
 */
function getLocRoot() {
  return env.LOC_ROOT || cwd();
}

/**
 * Call LOC and return parsed JSON.
 */
function callLoc(args) {
  const binary = findLocBinary();
  const root = getLocRoot();

  const cmdArgs = [`--root=${root}`, ...args];

  try {
    const stdout = execFileSync(binary, cmdArgs, {
      encoding: "utf-8",
      timeout: LOC_TIMEOUT_MS,
      windowsHide: true,
    });
    try {
      return JSON.parse(stdout);
    } catch {
      return { textOutput: stdout };
    }
  } catch (err) {
    if (err.code === "ENOENT") {
      throw new Error(`loc binary not found: ${binary}`);
    }
    throw new Error(
      `loc failed (exit=${err.status || "signal"}): ${err.stderr || err.stdout || err.message}`
    );
  }
}

// ---------------------------------------------------------------------------
// Tool handlers
// ---------------------------------------------------------------------------

function makeHandler(locArgsBuilder) {
  return (args) => {
    const locArgs = locArgsBuilder(args);
    const result = callLoc(locArgs);
    return {
      content: [
        {
          type: "text",
          text: JSON.stringify(result, null, 2),
        },
      ],
    };
  };
}

function handleError(err) {
  return {
    content: [
      {
        type: "text",
        text: JSON.stringify(
          {
            error: err.name === "Error" && err.message.includes("binary")
              ? "loc_binary_not_found"
              : "loc_command_failed",
            message: err.message,
          },
          null,
          2
        ),
      },
    ],
  };
}

// ---------------------------------------------------------------------------
// Tool definitions
// ---------------------------------------------------------------------------

const TOOLS = [
  {
    name: "loc_query",
    description:
      "Search the LOC index for symbols, text patterns, or file names. " +
      "Returns files, positions, and optional surrounding code. " +
      "Prefer this over raw grep for symbol lookups.",
    inputSchema: {
      type: "object",
      properties: {
        term: { type: "string", description: "Search term (regex or text)" },
        kind: {
          type: "string",
          enum: ["symbol", "text", "file", "auto"],
          description: "Kind of search",
          default: "auto",
        },
        limit: { type: "integer", description: "Max results", default: 20 },
      },
      required: ["term"],
    },
  },
  {
    name: "loc_ls",
    description: "List filesystem contents under a path.",
    inputSchema: {
      type: "object",
      properties: {
        path: { type: "string", description: "Directory path", default: "." },
        depth: { type: "integer", description: "Recursion depth", default: 1 },
        pattern: { type: "string", description: "Glob filter" },
      },
    },
  },
  {
    name: "loc_tree",
    description: "Show the indexed project directory hierarchy.",
    inputSchema: {
      type: "object",
      properties: {
        path: { type: "string", description: "Root path", default: "." },
        depth: { type: "integer", description: "Max depth", default: 3 },
      },
    },
  },
  {
    name: "loc_outline",
    description: "Get file outline: symbols, signatures, line ranges.",
    inputSchema: {
      type: "object",
      properties: {
        file: { type: "string", description: "File path (relative to root)" },
      },
      required: ["file"],
    },
  },
  {
    name: "loc_read",
    description: "Read file content with optional line ranges and token limits.",
    inputSchema: {
      type: "object",
      properties: {
        file: { type: "string", description: "File path" },
        lines: {
          type: "string",
          description: "Range, e.g. '80:140' or '80:'",
        },
        max_tokens: {
          type: "integer",
          description: "Max tokens",
          default: 1200,
        },
      },
      required: ["file"],
    },
  },
  {
    name: "loc_scope",
    description: "Read function/class/module scope by scope ID.",
    inputSchema: {
      type: "object",
      properties: {
        scope_id: {
          type: "string",
          description: "Scope ID (e.g., 'scope:17:80:124')",
        },
        max_tokens: { type: "integer", description: "Max tokens", default: 1200 },
      },
      required: ["scope_id"],
    },
  },
  {
    name: "loc_check",
    description: "Check LOC index readiness, stats, or service status.",
    inputSchema: {
      type: "object",
      properties: {
        check_type: {
          type: "string",
          enum: ["index-age", "stats", "service-status"],
          description: "What to check",
          default: "service-status",
        },
      },
    },
  },
  {
    name: "loc_complete",
    description: "Get completion candidates for partial input.",
    inputSchema: {
      type: "object",
      properties: {
        partial: { type: "string", description: "Partial input" },
        limit: { type: "integer", description: "Max completions", default: 20 },
      },
      required: ["partial"],
    },
  },
  {
    name: "loc_index",
    description: "Build, repair, or wait for the .LOC index.",
    inputSchema: {
      type: "object",
      properties: {
        action: {
          type: "string",
          enum: ["build", "repair", "wait"],
          description: "Index action",
          default: "build",
        },
      },
    },
  },
];

// ---------------------------------------------------------------------------
// Argument builders — map tool arguments to loc --agent:* CLI args
// ---------------------------------------------------------------------------

function buildLocArgs(name, args) {
  switch (name) {
    case "loc_query": {
      const a = [
        "--agent:query",
        `--term=${args.term}`,
        `--kind=${args.kind || "auto"}`,
        `--limit=${args.limit || 20}`,
        "--json",
      ];
      return a;
    }
    case "loc_ls": {
      const a = [
        "--agent:ls",
        `--path=${args.path || "."}`,
        `--depth=${args.depth || 1}`,
        "--json",
      ];
      if (args.pattern) a.push(`--pattern=${args.pattern}`);
      return a;
    }
    case "loc_tree": {
      return [
        "--agent:tree",
        `--path=${args.path || "."}`,
        `--depth=${args.depth || 3}`,
        "--json",
      ];
    }
    case "loc_outline": {
      return ["--agent:outline", `--file=${args.file}`, "--json"];
    }
    case "loc_read": {
      const a = [
        "--agent:read",
        `--file=${args.file}`,
        `--max-tokens=${args.max_tokens || 1200}`,
        "--json",
      ];
      if (args.lines) a.push(`--lines=${args.lines}`);
      return a;
    }
    case "loc_scope": {
      return [
        "--agent:scope",
        `--scope-id=${args.scope_id}`,
        `--max-tokens=${args.max_tokens || 1200}`,
        "--json",
      ];
    }
    case "loc_check": {
      const checkType = args.check_type || "service-status";
      return ["--agent:check", `--${checkType}`, "--json"];
    }
    case "loc_complete": {
      return [
        "--agent:complete",
        `${args.partial}`,
        `--limit=${args.limit || 20}`,
        "--json",
      ];
    }
    case "loc_index": {
      return ["--agent:check", "--stats", "--service-status", "--json"];
    }
    default:
      throw new Error(`Unknown tool: ${name}`);
  }
}

// ---------------------------------------------------------------------------
// Server implementation
// ---------------------------------------------------------------------------

const server = new Server(
  {
    name: SERVER_NAME,
    version: SERVER_VERSION,
  },
  {
    capabilities: {
      tools: {},
    },
  }
);

// Register tool list handler
server.setRequestHandler(ListToolsRequestSchema, async () => ({
  tools: TOOLS,
}));

// Register tool call handler
server.setRequestHandler(CallToolRequestSchema, async (request) => {
  const { name, arguments: args } = request.params;
  try {
    const locArgs = buildLocArgs(name, args || {});
    const result = callLoc(locArgs);
    return {
      content: [
        {
          type: "text",
          text: JSON.stringify(result, null, 2),
        },
      ],
    };
  } catch (err) {
    return handleError(err);
  }
});

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

async function main() {
  // Validate loc binary before starting
  try {
    findLocBinary();
  } catch (err) {
    console.error(`[loc-mcp] WARNING: ${err.message}`);
    console.error("[loc-mcp] The server will start but tool calls will fail until loc is available.");
  }

  const transport = new StdioServerTransport();
  await server.connect(transport);
  console.error(`[loc-mcp] Server "${SERVER_NAME} v${SERVER_VERSION}" running on stdio`);
}

main().catch((err) => {
  console.error("[loc-mcp] Fatal error:", err);
  exit(1);
});
