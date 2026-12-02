# ==== Purpose ====
#
# Executes the 'mysql' command line client against the Binlog Server Utility
# replication source listener once for every authentication combination
# from the 'auth_combinations' table matching the specified condition
# (in the order of their 'id') and checks the outcome against the
# 'expected_result' of the combination: 0 means that the client is
# expected to succeed, a number <N> means that the client is expected to fail
# with 'ERROR <N>' printed to its stderr.
#
# ==== Usage ====
#
# --let $combinations_condition = SQL condition
# --source ../include/rs_authentication_run_combinations.inc
#
# Parameters:
#   $combinations_condition
#     SQL condition (WHERE clause) selecting combinations to execute.
#   $mysql_client_base
#     Common part of the 'mysql' client command line (host, port).
#   $probe_query
#     A query to execute after successful authentication.
#   $mysql_client_ssl_mode
#     SSL mode to use for the 'mysql' client
#     (e.g., DISABLED, PREFERRED, REQUIRED, VERIFY_CA, VERIFY_IDENTITY).
#   $binsrv_source_ssl_ca_cert
#     Path to the source SSL CA certificate file
#     (needed only when $mysql_client_ssl_mode is either VERIFY_CA or VERIFY_IDENTITY)
#   $binsrv_auth_user
#     Valid user name.
#   $binsrv_auth_password
#     Valid password.
#   $binsrv_auth_rsa_public_key
#     Path to the server's RSA public key file.
#   $combinations_restart_required
#     Whether the PBS should be restarted for each combinations or not.
#

if (!$combinations_condition)
{
  --die ERROR IN TEST: 'combinations_condition' parameter not specified
}

--let $client_ssl_options = --ssl-mode=$mysql_client_ssl_mode
if (`SELECT '$mysql_client_ssl_mode' IN ('VERIFY_CA', 'VERIFY_IDENTITY')`)
{
  --let $client_ssl_options = $client_ssl_options --ssl-ca=$binsrv_source_ssl_ca_cert
}

--let $combination_count = `SELECT COUNT(*) FROM auth_combinations WHERE $combinations_condition`
--let $combination_index = 0
while ($combination_index < $combination_count)
{
  if ($combinations_restart_required)
  {
    --source ../include/start_proc_in_background.inc
    --source ../include/wait_for_listening_port.inc
  }
  --let $combination_id = `SELECT id FROM auth_combinations WHERE $combinations_condition ORDER BY id LIMIT 1 OFFSET $combination_index`

  --disable_query_log
  eval SELECT
      CONCAT_WS(' ',
        '$client_ssl_options',
        CASE user WHEN 'valid' THEN '--user=$binsrv_auth_user' ELSE '--user=wrong_$binsrv_auth_user' END,
        CASE password WHEN 'valid' THEN '--password=$binsrv_auth_password' WHEN 'invalid' THEN '--password=wrong_$binsrv_auth_password' ELSE '--password=' END,
        CASE key_option WHEN 'path' THEN '--server-public-key-path=$binsrv_auth_rsa_public_key' WHEN 'get' THEN '--get-server-public-key' ELSE '' END,
        CASE plugin WHEN 'matching' THEN '--default-auth=caching_sha2_password' ELSE '--default-auth=mysql_native_password' END
      ) INTO @combination_options
    FROM auth_combinations
    WHERE id = $combination_id;
  --enable_query_log
  --let $combination_options = `SELECT @combination_options`
  --let $combination_expected_error = `SELECT expected_result FROM auth_combinations WHERE id = $combination_id`

  if (!$combination_expected_error)
  {
    --exec $mysql_client_base $combination_options -e "$probe_query" >/dev/null 2>&1
  }
  if ($combination_expected_error)
  {
    --let $combination_stderr_path = $MYSQLTEST_VARDIR/tmp/rs_authentication_combination_stderr.txt
    --error 1
    --exec $mysql_client_base $combination_options -e "$probe_query" >/dev/null 2>$combination_stderr_path

    # the number of failing combinations differs between SSL modes, so
    # assert_grep.inc must not echo anything into the result file
    --let $include_silent = 1
    --let $assert_text = the client must fail with ERROR $combination_expected_error
    --let $assert_file = $combination_stderr_path
    --let $assert_select = ^ERROR $combination_expected_error \(
    --let $assert_match =
    --let $assert_count = 1
    --source include/assert_grep.inc
    --let $include_silent = 0

    --remove_file $combination_stderr_path
  }

  if ($combinations_restart_required)
  {
    --source ../include/terminate_proc.inc
    --source ../include/kill_binlog_dump_connection.inc
  }
  --inc $combination_index
}
