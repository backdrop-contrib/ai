# AI MCP

Exposes `ai_tools` as an MCP-compatible HTTP endpoint for the Backdrop CMS AI module. Allows external MCP clients (such as Claude Desktop or other AI assistants) to discover and call registered AI tools on your site.

## Requirements

- `ai` module
- `ai_tools` module

## Installation

- Install this module using the official [Backdrop CMS instructions](https://backdropcms.org/user-guide/modules).

## Configuration

1. Go to **Administration > Configuration > Services > MCP** (`admin/config/services/mcp`).
2. Add a server. Set the user ID that tool calls run as (use a dedicated
   low-privilege account) and any tool restrictions.
3. Save. The Bearer token is generated and shown once; only its SHA-256 hash
   is stored, so exported config never contains a usable token. To replace a
   lost token, edit the server and check **Generate a new Bearer token**.
4. Point your MCP client at the endpoint URL shown on the configuration page,
   sending the token in an `Authorization: Bearer <token>` header.

### Write tools are off by default

Each server exposes only read-only tools unless **Allow write tools** is
checked. With it off, write tools (marked *(writes)* in the tool list) are
hidden from `tools/list` and refused by `tools/call`.

### Changes wait for approval

With **Allow write tools** on, a write tool call does not run right away. It
waits on the **Approvals** page
(`admin/config/services/mcp/approvals`) until someone who can manage MCP
servers approves or rejects it. An approved call runs once, as the server's
user. Requests expire after 3 days. A client misled by instructions hidden in
content it read, such as text in an image, then cannot change the site by
itself.

**Run write tools without approval** turns this off for one server. While any
server uses it, no MCP server on the site returns images or offers tools that
read images.

A tool counts as a write unless it declares `operation` as `read`, `explain`,
`transform` or `propose`, and is not marked `destructive`.

See [Tools, write access and prompt injection](../../docs/prompt-injection.md)
for the reasons behind these rules.

## Issues

Bugs and feature requests should be reported in the [Issue Queue](https://github.com/backdrop-contrib/ai_mcp/issues).

## Current Maintainer

[Justin Keiser](https://github.com/keiserjb)

## Credits

- Created for Backdrop CMS by [Justin Keiser](https://github.com/keiserjb).
- Developed with AI assistance.

## License

This project is GPL v2 software. See the LICENSE.txt file in this directory for complete text.
