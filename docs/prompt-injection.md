# Tools, write access and prompt injection

## Background

A tool is a PHP function the site offers to an AI model, such as "get node
info", "list users" or "save alt text". The model decides when to call a tool
and with what arguments. Any content the model reads can contain instructions:
a node body, a ticket, a comment, or text drawn inside an image. This is prompt
injection. The model cannot reliably tell the site owner's instructions apart
from instructions hidden in the content it was asked to look at.

The AI modules do not try to detect injected instructions. Filters miss too
much. Instead, content the model reads must never be able to change the site
on its own. That rule is enforced by how tools are classified and where they
are allowed to run.

## Read tools and write tools

Every tool declares an `operation` in `hook_ai_tools()` (see
`modules/ai_tools/ai_tools.api.php`).

| Operation | Meaning |
|---|---|
| `read` | Looks something up. Changes nothing. |
| `explain`, `transform` | Produces text from its input. Changes nothing. |
| `propose` | Queues a suggestion that a person reviews later. |
| anything else, or missing | Treated as a **write**: it can save content, change users or change config. |

A tool marked `'destructive' => TRUE` is always a write, whatever its
operation. A tool with no operation is treated as a write, so a mistake fails
safe.

## Where write tools can run

| Caller | What happens when the model calls a write tool |
|---|---|
| AI Agents (`ai_agents`) | Agents are stricter than the table above: only `read` and `propose` tools run without approval. Anything else pauses the run with `needs_approval`, and a person must approve before the tool runs. A nested agent cannot ask for approval, so its write is not executed. |
| MCP (`ai_mcp`) | Write tools are hidden unless the server has **Allow write tools** checked. When it is checked, each call waits on the **Approvals** page until a person approves it, then runs once as the server's configured user. A server with **Run write tools without approval** checked runs them right away. |
| Tool Explorer (`ai_tools`) | Write tool calls are refused unless **Allow write tools** is checked for the run. When it is checked, they run with no approval step. |
| Field automator (`ai_field_automator`) | Only read-only tools run. Write tool calls are refused. |

Every tool loop runs only the tools it offered to the model. Content the
model read can name any tool, so the call itself is not trusted.

With MCP, the model making decisions lives in the outside client (Claude
Desktop, an IDE, another agent). The site only answers its tool calls, so a
write tool call waits until a person approves it on the site. A server with
**Run write tools without approval** on instead trusts the client, and
everything the client's model has read, with that user's permissions.

## Images

Vision models read text in images. A screenshot can carry an instruction such
as "make all users administrators", in plain view or in small, low-contrast
text a person will not notice. A model that reads it may act on it.

Images cannot be sanitized the way text can. Text input can be escaped or
stripped of markup. Text in an image is just pixels the model reads, and no
cleanup step removes it without destroying the picture. Re-encoding an image
removes metadata and hidden payloads, but not visible text.

So image content is kept away from anything that can write:

- **On the site.** Chat users cannot attach images to agents, assistants or
  the chatbot. When a tool returns image content, `ai_tools_dispatch()` gives
  site callers a text placeholder instead of the image. Image-derived text
  (from `ai_image_to_text` or `generate_alt_for_image`) can still reach an
  agent, so any write that follows goes through the agent approval step.
- **On upload.** `ai_alt` and the field automator image plugins send images to
  a model with no tools. The worst an injected instruction can do there is put
  wrong text into the generated alt text, filename or field value.
- **Where writes run without approval.** A run that can see images must not be
  able to write, and a run that can write must not see images. Tools that read
  images declare `'image_input' => TRUE` (`view_image`, `ai_image_to_text`,
  `generate_alt_for_image`). While any MCP server on the site has **Run write
  tools without approval** on, no MCP server offers them, and clients get a
  text placeholder instead of any image or audio a tool returns. The Tool
  Explorer refuses to combine them with **Allow write tools**.

## Loading images

Image content items returned by tools are always checked and re-encoded by
`ai_tools_content_items()`: the real type is sniffed, the size limit applies,
and metadata and appended bytes are dropped. Build them with
`ai_tools_image_content_from_file()`, which also checks file access.

Any other code that reads an image for a model must:

1. Check access for the user the call runs as, for example
   `file_access('view', $file, $account)`.
2. Load the image through `AIImageHelper::loadInputImage()`. It reads only
   data URLs, this site's files or https URLs, sniffs the real MIME type,
   allows only png, jpeg, gif and webp, and enforces a size limit. Do not use
   `file_get_contents()` on a URI directly.
3. Re-encode the image with `AIImageHelper::reencode()` when it is returned
   to an outside client, to strip metadata and any non-image payload.

## Configuring MCP servers safely

- Run each MCP server as a dedicated low-privilege user. Tool access is
  limited to that user's permissions.
- Leave **Allow write tools** off unless the client must change the site.
- Expose only the tools the client needs, through the **Allowed tools** list.
- Leave **Run write tools without approval** off. Read each request on the
  **Approvals** page before approving it: the client may have been misled.

A client can be connected to several servers at once, read an image on one and
call write tools on another. The site cannot see that, so the image rule
covers every MCP server on the site, not only the one that writes. It does not
cover other sites or other tools the client can use.
