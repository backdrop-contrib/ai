<?php

/**
 * @file
 * JSON-RPC 2.0 dispatcher for the AI MCP endpoint.
 *
 * Routes incoming method calls to the appropriate MCP handler function.
 */

/**
 * Dispatches a decoded JSON-RPC request body to the appropriate handler.
 *
 * @param array $body
 *   Decoded JSON-RPC 2.0 request body.
 * @param array $server
 *   Authenticated server config array.
 *
 * @return array
 *   JSON-RPC 2.0 response array (success or error).
 */
function ai_mcp_jsonrpc_dispatch(array $body, array $server) {
  module_load_include('inc', 'ai_mcp', 'includes/ai_mcp.auth');
  module_load_include('inc', 'ai_mcp', 'includes/ai_mcp.tools');

  $id     = isset($body['id'])     ? $body['id']     : NULL;
  $method = isset($body['method']) ? $body['method'] : '';
  $params = isset($body['params']) ? $body['params'] : [];

  // JSON-RPC notifications expect no response at all. MCP clients send
  // notifications/initialized right after the handshake — answering it with
  // a Method-not-found error breaks strict clients.
  if (strpos($method, 'notifications/') === 0) {
    return NULL;
  }

  switch ($method) {
    case 'initialize':
      return ai_mcp_method_initialize($id, $params, $server);

    case 'ping':
      return [
        'jsonrpc' => '2.0',
        'id'      => $id,
        'result'  => new stdClass(),
      ];

    case 'tools/list':
      return ai_mcp_method_tools_list($id, $params, $server);

    case 'tools/call':
      return ai_mcp_method_tools_call($id, $params, $server);

    default:
      return ai_mcp_jsonrpc_error($id, -32601, 'Method not found');
  }
}

/**
 * Handles the MCP 'initialize' method.
 *
 * Returns protocol version, capabilities, and server identification.
 *
 * @param mixed $id
 *   JSON-RPC request id.
 * @param array $params
 *   Request parameters (unused for initialize).
 * @param array $server
 *   Authenticated server config array.
 *
 * @return array
 *   JSON-RPC 2.0 success response.
 */
function ai_mcp_method_initialize($id, array $params, array $server) {
  $label = !empty($server['label']) ? $server['label'] : 'Backdrop MCP';

  return [
    'jsonrpc' => '2.0',
    'id'      => $id,
    'result'  => [
      'protocolVersion' => '2024-11-05',
      'capabilities'    => [
        'tools' => new stdClass(),
      ],
      'serverInfo'      => [
        'name'    => $label,
        'version' => '1.0',
      ],
    ],
  ];
}

/**
 * Handles the MCP 'tools/list' method.
 *
 * Returns all available tools (optionally filtered by server config).
 *
 * @param mixed $id
 *   JSON-RPC request id.
 * @param array $params
 *   Request parameters (cursor support reserved for future use).
 * @param array $server
 *   Authenticated server config array.
 *
 * @return array
 *   JSON-RPC 2.0 success response with tools array.
 */
function ai_mcp_method_tools_list($id, array $params, array $server) {
  // Only tools this server may call: its allowlist (if set), and write
  // tools only when the server has opted in to them.
  $mcp_tools = [];
  foreach (ai_tools_get_tools() as $key => $tool) {
    if (ai_mcp_server_allows_tool($server, $key, $tool)) {
      $mcp_tools[] = _ai_mcp_tool_to_mcp_schema($key, $tool);
    }
  }

  return [
    'jsonrpc' => '2.0',
    'id'      => $id,
    'result'  => [
      'tools' => $mcp_tools,
    ],
  ];
}

/**
 * Handles the MCP 'tools/call' method.
 *
 * Dispatches the named tool via ai_tools_dispatch_content() and wraps the
 * result in the MCP content envelope. Tools that return content items (for
 * example images) are passed through; other results become one text item.
 *
 * @param mixed $id
 *   JSON-RPC request id.
 * @param array $params
 *   Request parameters: 'name' (string) and 'arguments' (array).
 * @param array $server
 *   Authenticated server config array.
 *
 * @return array
 *   JSON-RPC 2.0 response with MCP content envelope.
 */
function ai_mcp_method_tools_call($id, array $params, array $server) {
  $tool_name = isset($params['name'])      ? $params['name']      : '';
  $arguments = isset($params['arguments']) ? $params['arguments'] : [];

  if (empty($tool_name)) {
    return ai_mcp_jsonrpc_error($id, -32602, 'Invalid params: tool name is required');
  }

  if (!is_array($arguments)) {
    $arguments = [];
  }

  // Verify the tool exists in the registry (also enforces user permissions).
  // Unknown, permission-hidden and server-disallowed tools all get the same
  // protocol error, so a caller cannot tell which case applies.
  $all_tools = ai_tools_get_tools();
  if (!isset($all_tools[$tool_name])) {
    return ai_mcp_jsonrpc_error($id, -32602, 'Tool not available on this server');
  }

  // Enforce the server's allowlist and its write-tool opt-in. Checked here as
  // well as in tools/list because a client can call a tool it was never shown.
  if (!ai_mcp_server_allows_tool($server, $tool_name, $all_tools[$tool_name])) {
    if (ai_mcp_tool_is_write($all_tools[$tool_name]) && empty($server['allow_write_tools'])) {
      watchdog('ai_mcp', 'Refused write tool %tool on MCP server %server: write tools are not enabled for this server.', [
        '%tool' => $tool_name,
        '%server' => $server['id'] ?? '',
      ], WATCHDOG_WARNING);
    }
    return ai_mcp_jsonrpc_error($id, -32602, 'Tool not available on this server');
  }

  // Text the client has read may have told it to make this call, so a person
  // approves changes before they run.
  if (ai_mcp_tool_is_write($all_tools[$tool_name]) && !ai_mcp_server_skips_approval($server)) {
    module_load_include('inc', 'ai_mcp', 'includes/ai_mcp.approvals');
    $queued = ai_mcp_queue_call($server, $tool_name, $arguments);
    return [
      'jsonrpc' => '2.0',
      'id'      => $id,
      'result'  => [
        'content' => [['type' => 'text', 'text' => json_encode($queued)]],
        'isError' => isset($queued['error']),
      ],
    ];
  }

  // Dispatch and wrap in MCP content envelope.
  try {
    // Content items pass through as they are, so a tool can return images.
    $content = ai_tools_dispatch_content($tool_name, $arguments);
    // Images and audio are left out while any server can write without
    // approval: instructions in them could steer the client into changing
    // the site. The client gets the same text rendering site callers get.
    if (array_diff(array_column($content, 'type'), ['text']) && !ai_mcp_images_allowed($server)) {
      $content = [['type' => 'text', 'text' => ai_tools_content_to_text($content, 'an MCP server on this site runs write tools without approval')]];
    }
    // Tools report failure as a top-level 'error' key. MCP expects tool
    // execution errors to be flagged with isError so clients notice them.
    $is_error = FALSE;
    if (count($content) === 1 && $content[0]['type'] === 'text') {
      $decoded = json_decode($content[0]['text'], TRUE);
      $is_error = is_array($decoded) && array_key_exists('error', $decoded);
    }
    return [
      'jsonrpc' => '2.0',
      'id'      => $id,
      'result'  => [
        'content' => $content,
        'isError' => $is_error,
      ],
    ];
  }
  catch (\Throwable $e) {
    watchdog('ai_mcp', 'Tool execution error for @tool: @error', [
      '@tool' => $tool_name,
      '@error' => $e->getMessage(),
    ], WATCHDOG_ERROR);
    return [
      'jsonrpc' => '2.0',
      'id'      => $id,
      'result'  => [
        'content' => [
          [
            'type' => 'text',
            'text' => 'Tool execution error.',
          ],
        ],
        'isError' => TRUE,
      ],
    ];
  }
}
