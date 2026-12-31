<?php

/**
 * @file
 * Approval of write tool calls made by MCP clients.
 */

/**
 * Stores a write tool call so a person can approve it.
 *
 * @param array $server
 *   The MCP server that received the call.
 * @param string $tool_name
 *   The tool the client called.
 * @param array $arguments
 *   The arguments the client sent.
 *
 * @return array
 *   What to tell the client: a pending notice, or an 'error'.
 */
function ai_mcp_queue_call(array $server, $tool_name, array $arguments) {
  $json = json_encode($arguments);
  if ($json === FALSE) {
    return ['error' => 'The arguments could not be read.'];
  }
  $waiting = db_query("SELECT COUNT(*) FROM {ai_mcp_pending_call} WHERE server_id = :server AND status = 'pending' AND created >= :oldest", [
    ':server' => $server['id'],
    ':oldest' => REQUEST_TIME - AI_MCP_APPROVAL_LIFETIME,
  ])->fetchField();
  if ($waiting >= AI_MCP_APPROVAL_LIMIT) {
    return ['error' => 'Not run: too many changes are already waiting for approval on this site.'];
  }

  $id = db_insert('ai_mcp_pending_call')
    ->fields([
      'server_id' => $server['id'],
      'uid' => (int) ($server['uid'] ?? 0),
      'tool' => $tool_name,
      'arguments' => $json,
      'status' => 'pending',
      'created' => REQUEST_TIME,
    ])
    ->execute();

  return [
    'status' => 'pending_approval',
    'request_id' => (int) $id,
    'message' => 'Nothing has changed yet. A person must approve this on the site at ' . url('admin/config/services/mcp/approvals', ['absolute' => TRUE]) . '. Tell the user, and do not send the same request again.',
  ];
}

/**
 * Runs an approved call once, as the user its server is configured with.
 *
 * @param int $id
 *   The request ID.
 *
 * @return array
 *   'status' ('done', 'failed' or 'gone') and 'message'.
 */
function ai_mcp_approve_call($id) {
  $call = _ai_mcp_claim_call($id, 'running');
  if (!$call) {
    return ['status' => 'gone', 'message' => t('This request was already handled or has expired.')];
  }

  module_load_include('inc', 'ai_mcp', 'includes/ai_mcp.tools');
  $error = '';
  $output = '';
  $server = ai_mcp_server_load($call->server_id);
  $account = $call->uid ? user_load($call->uid) : backdrop_anonymous_user();
  // Things may have changed since the client asked.
  if (!$server) {
    $error = t('The MCP server no longer exists.');
  }
  elseif ((int) ($server['uid'] ?? 0) !== (int) $call->uid) {
    $error = t('The MCP server now runs as a different user.');
  }
  elseif (!$account || ($call->uid && empty($account->status))) {
    $error = t('The user this server runs as is blocked or missing.');
  }
  else {
    try {
      $output = ai_mcp_run_as($account, function () use ($server, $call) {
        $tools = ai_tools_get_tools();
        if (!isset($tools[$call->tool]) || !ai_mcp_server_allows_tool($server, $call->tool, $tools[$call->tool])) {
          return json_encode(['error' => 'This tool is no longer available on this server.']);
        }
        return ai_tools_dispatch($call->tool, json_decode($call->arguments, TRUE));
      });
      $decoded = json_decode($output, TRUE);
      if (is_array($decoded) && array_key_exists('error', $decoded)) {
        $error = is_string($decoded['error']) ? $decoded['error'] : json_encode($decoded['error']);
      }
    }
    catch (\Throwable $e) {
      watchdog_exception('ai_mcp', $e);
      $error = t('The tool failed. See the site log for details.');
    }
  }

  $status = $error === '' ? 'done' : 'failed';
  db_update('ai_mcp_pending_call')
    ->fields(['status' => $status, 'result' => $error === '' ? $output : $error])
    ->condition('id', $call->id)
    ->execute();
  _ai_mcp_log_decision($call, $status);
  return ['status' => $status, 'message' => $error];
}

/**
 * Rejects a call, so it never runs.
 *
 * @return bool
 *   FALSE when the request was already handled or has expired.
 */
function ai_mcp_reject_call($id) {
  $call = _ai_mcp_claim_call($id, 'rejected');
  if ($call) {
    _ai_mcp_log_decision($call, 'rejected');
  }
  return (bool) $call;
}

/**
 * Takes a call out of the queue, so only one decision can ever apply to it.
 */
function _ai_mcp_claim_call($id, $status) {
  global $user;
  $claimed = db_update('ai_mcp_pending_call')
    ->fields(['status' => $status, 'decided_by' => $user->uid, 'decided_at' => REQUEST_TIME])
    ->condition('id', $id)
    ->condition('status', 'pending')
    ->condition('created', REQUEST_TIME - AI_MCP_APPROVAL_LIFETIME, '>=')
    ->execute();
  return $claimed ? db_query('SELECT * FROM {ai_mcp_pending_call} WHERE id = :id', [':id' => $id])->fetchObject() : FALSE;
}

/**
 * Logs what happened to a call.
 */
function _ai_mcp_log_decision($call, $status) {
  watchdog('ai_mcp', 'MCP request @id (%tool on server %server): @status.', [
    '@id' => $call->id,
    '%tool' => $call->tool,
    '%server' => $call->server_id,
    '@status' => $status,
  ]);
}

/**
 * Formats arguments for review, in full and with hidden characters visible.
 */
function _ai_mcp_format_arguments($json) {
  $text = json_encode(json_decode($json), JSON_PRETTY_PRINT | JSON_UNESCAPED_SLASHES | JSON_UNESCAPED_UNICODE);
  // Invisible characters could hide or reorder part of what is approved.
  return preg_replace_callback('/[\p{Cf}\p{Co}\p{Zl}\p{Zp}]/u', function ($match) {
    return trim(json_encode($match[0]), '"');
  }, $text);
}

/**
 * Form: write tool calls that wait for approval, and recent decisions.
 */
function ai_mcp_approvals_form($form, &$form_state) {
  $servers = ai_mcp_server_load_all();
  $calls = db_query("SELECT * FROM {ai_mcp_pending_call} WHERE status = 'pending' AND created >= :oldest ORDER BY id", [':oldest' => REQUEST_TIME - AI_MCP_APPROVAL_LIFETIME])->fetchAll();

  $form['help'] = [
    '#markup' => '<p>' . t('AI clients connected over MCP asked to make these changes. Nothing runs until you approve it. Read the details first: a client can be misled by text it has read.') . '</p>',
  ];
  if (!$calls) {
    $form['empty'] = ['#markup' => '<p>' . t('Nothing is waiting for approval.') . '</p>'];
  }

  foreach ($calls as $call) {
    $account = $call->uid ? user_load($call->uid) : FALSE;
    $form['call_' . $call->id] = [
      '#type' => 'fieldset',
      '#title' => check_plain($call->tool),
      'details' => [
        '#markup' => '<p>' . t('Asked by %server @time ago. Runs as %user.', [
          '%server' => $servers[$call->server_id]['label'] ?? $call->server_id,
          '@time' => format_interval(REQUEST_TIME - $call->created),
          '%user' => $account ? $account->name : t('anonymous'),
        ]) . '</p><pre style="white-space: pre-wrap; overflow-wrap: anywhere;">' . check_plain(_ai_mcp_format_arguments($call->arguments)) . '</pre>',
      ],
      'approve' => [
        '#type' => 'submit',
        '#name' => 'approve_' . $call->id,
        '#value' => t('Approve and run'),
        '#call_id' => $call->id,
        '#decision' => 'approve',
      ],
      'reject' => [
        '#type' => 'submit',
        '#name' => 'reject_' . $call->id,
        '#value' => t('Reject'),
        '#call_id' => $call->id,
        '#decision' => 'reject',
      ],
    ];
  }

  $rows = [];
  foreach (db_query("SELECT * FROM {ai_mcp_pending_call} WHERE status <> 'pending' ORDER BY decided_at DESC, id DESC LIMIT 20") as $call) {
    $account = $call->decided_by ? user_load($call->decided_by) : FALSE;
    $rows[] = [
      check_plain($call->tool),
      check_plain($servers[$call->server_id]['label'] ?? $call->server_id),
      check_plain($call->status),
      $account ? check_plain($account->name) : '',
      format_date($call->decided_at, 'short'),
      check_plain(truncate_utf8((string) $call->result, 200, TRUE, TRUE)),
    ];
  }
  if ($rows) {
    $form['history'] = [
      '#type' => 'fieldset',
      '#title' => t('Recent decisions'),
      'table' => [
        '#theme' => 'table',
        '#header' => [t('Tool'), t('Server'), t('Status'), t('Decided by'), t('Date'), t('Result')],
        '#rows' => $rows,
      ],
    ];
  }
  return $form;
}

/**
 * Submit handler: approves or rejects one call.
 */
function ai_mcp_approvals_form_submit($form, &$form_state) {
  $button = $form_state['triggering_element'];
  if (empty($button['#call_id'])) {
    return;
  }
  if ($button['#decision'] === 'approve') {
    $result = ai_mcp_approve_call($button['#call_id']);
    if ($result['status'] === 'done') {
      backdrop_set_message(t('The change was made.'));
    }
    elseif ($result['status'] === 'gone') {
      backdrop_set_message($result['message'], 'warning');
    }
    else {
      backdrop_set_message(t('The tool did not finish: @error', ['@error' => $result['message']]), 'error');
    }
  }
  elseif (ai_mcp_reject_call($button['#call_id'])) {
    backdrop_set_message(t('Rejected. Nothing was changed.'));
  }
  else {
    backdrop_set_message(t('This request was already handled or has expired.'), 'warning');
  }
}
