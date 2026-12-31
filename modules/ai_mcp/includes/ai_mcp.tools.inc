<?php

/**
 * @file
 * Tool schema mapping helpers for the AI MCP module.
 *
 * Converts ai_tools registry entries into MCP-compatible tool descriptors.
 */

/**
 * Maps a single ai_tools entry to an MCP tool schema object.
 *
 * @param string $tool_key
 *   The registry key (tool name) from ai_tools_get_tools().
 * @param array $tool
 *   The tool definition array as returned by ai_tools_get_tools().
 *
 * @return array
 *   MCP tool descriptor with name, description, inputSchema, and annotations.
 */
function _ai_mcp_tool_to_mcp_schema($tool_key, array $tool) {
  $fn = isset($tool['definition']['function']) ? $tool['definition']['function'] : [];

  $name        = isset($fn['name'])        ? $fn['name']        : $tool_key;
  $description = isset($fn['description']) ? $fn['description'] : '';
  $parameters  = isset($fn['parameters'])  ? $fn['parameters']  : ['type' => 'object', 'properties' => new stdClass()];

  $operation   = isset($tool['operation']) ? $tool['operation'] : '';
  $destructive = !empty($tool['destructive']);

  $read_only_ops = ['explain', 'read', 'transform'];
  $read_only = !$destructive && in_array($operation, $read_only_ops, TRUE);

  return [
    'name'        => $name,
    'description' => $description,
    'inputSchema' => $parameters,
    'annotations' => [
      'readOnlyHint'    => $read_only,
      'destructiveHint' => $destructive,
    ],
  ];
}

/**
 * Whether a tool can change site state.
 *
 * @see ai_tools_is_write_tool()
 */
function ai_mcp_tool_is_write(array $tool) {
  return ai_tools_is_write_tool($tool);
}

/**
 * Whether a server may list and call a tool.
 *
 * Write tools are only exposed when the server explicitly opts in with
 * 'allow_write_tools', and the per-server allowlist (when set) still applies
 * on top. Their calls wait for approval, see ai_mcp_queue_call().
 *
 * Tools that read images are only offered while every write needs approval,
 * see ai_mcp_images_allowed().
 */
function ai_mcp_server_allows_tool(array $server, $tool_key, array $tool) {
  $allowed = isset($server['tools']) ? array_filter((array) $server['tools']) : [];
  if (!empty($allowed) && !in_array($tool_key, $allowed, TRUE)) {
    return FALSE;
  }
  if (ai_mcp_tool_is_write($tool) && empty($server['allow_write_tools'])) {
    return FALSE;
  }
  if (ai_tools_tool_reads_images($tool) && !ai_mcp_images_allowed($server)) {
    return FALSE;
  }
  return TRUE;
}

/**
 * Whether a server runs write tools without a person approving them.
 */
function ai_mcp_server_skips_approval(array $server) {
  return !empty($server['allow_write_tools']) && !empty($server['write_without_approval']);
}

/**
 * Whether clients of a server may receive images or text read from images.
 *
 * Text in an image can tell a client to change the site. A client may be
 * connected to several servers, and the site cannot see that. So images are
 * only allowed while no server on the site writes without approval.
 */
function ai_mcp_images_allowed(array $server) {
  foreach (array_merge([$server], ai_mcp_server_load_all()) as $candidate) {
    if (ai_mcp_server_skips_approval($candidate)) {
      return FALSE;
    }
  }
  return TRUE;
}
