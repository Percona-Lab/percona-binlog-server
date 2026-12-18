# Percona Binary Log Server

`binlog_server` is a command line utility that can be considered as an enhanced version of [mysqlbinlog](https://dev.mysql.com/doc/refman/8.0/en/mysqlbinlog.html) in [--read-from-remote-server](https://dev.mysql.com/doc/refman/8.0/en/mysqlbinlog.html#option_mysqlbinlog_read-from-remote-server) mode which serves as a replication client and can stream binary log events from a remote [Oracle MySQL Server](https://www.mysql.com/) / [Percona Server for MySQL](https://www.percona.com/mysql/software/percona-server-for-mysql) both to a local filesystem and to a cloud storage (currently to `AWS S3` or `S3`-compatible service like `MinIO`). It is capable of automatically reconnecting to the remote server and resume operation from the point when it was previously stopped / terminated.

It is written in portable c++ following the c++23 standard best practices.

## Installation

### Prebuilt Binaries

Currently prebuilt binaries are not available.

### Building from source

#### Dependencies

- [CMake](https://cmake.org/) 3.20.0+
- [Clang](https://clang.llvm.org/) (`clang-15` .. `clang-20`) or [GCC](https://gcc.gnu.org/) (`gcc-12` .. `gcc-14`)
- [Boost libraries](https://www.boost.org/) 1.90.0 (git version, not the source tarball)
- [MySQL client library](https://dev.mysql.com/doc/c-api/8.0/en/) 8.0.x (`libmysqlclient`)
- [CURL library](https://curl.se/libcurl/) (`libcurl`) 8.6.0+
- [AWS SDK for C++](https://aws.amazon.com/sdk-for-cpp/) 1.11.774

#### Instructions

##### Creating a build workspace

```bash
mkdir ws
```
Every next step will assume that we are currently inside the `ws` directory unless explicitly stated otherwise.

##### Getting the build scripts and the source code

```bash
git clone https://github.com/percona/percona-binlog-server.git
```

##### Defining environment variables affecting build configurations

Define `BUILD_PRESET` depending on whether you want to build in `Debug`, `Release`, or `Debug` with `Address Sanitizer` configuration and which toolset you would like to use.

```bash
export BUILD_PRESET=<configuration>_<toolset>
```
The supported values for `<configuration>` are `debug`, `release`, and `asan`.
The supported values for `<toolset>` are `gcc14` and  `clang20`.

For instance, if you want to build in `RelWithDebInfo` configuration using `GCC 14`, please specify
```bash
export BUILD_PRESET=release_gcc14
```

##### Boost Libraries

###### Getting Boost Libraries source

```bash
git clone --recurse-submodules -b boost-1.90.0 --jobs=8 https://github.com/boostorg/boost.git
pushd boost
git switch -c required_release
popd
```

###### Copying CMake presets for Boost Libraries

```bash
cp ./percona-binlog-server/extra/cmake_presets/boost/CMakePresets.json ./boost
```

###### Configuring Boost Libraries

```bash
cmake ./boost --preset ${BUILD_PRESET}
```

###### Building Boost Libraries

```bash
cmake --build ./boost-build-${BUILD_PRESET} --parallel
```

###### Installing Boost Libraries

```bash
cmake --install ./boost-build-${BUILD_PRESET}
```

##### AWS SDK CPP Libraries

###### Getting AWS SDK CPP Libraries source

```bash
git clone --recurse-submodules -b 1.11.774 --jobs=8 https://github.com/aws/aws-sdk-cpp
pushd aws-sdk-cpp
git switch -c required_release
popd
```

###### Copying CMake presets for AWS SDK CPP Libraries

```bash
cp ./percona-binlog-server/extra/cmake_presets/aws-sdk-cpp/CMakePresets.json ./aws-sdk-cpp
```

###### Configuring AWS SDK CPP Libraries

```bash
cmake ./aws-sdk-cpp --preset ${BUILD_PRESET}
```

###### Building AWS SDK CPP Libraries

```bash
cmake --build ./aws-sdk-cpp-build-${BUILD_PRESET} --parallel
```

###### Installing AWS SDK CPP Libraries

```bash
cmake --install ./aws-sdk-cpp-build-${BUILD_PRESET}
```
##### Main Application

###### Getting Main Application source

Main application source code should have already been cloned from the git repo during the "Getting the build scripts and the source code" step.

###### Configuring Main Application

```bash
cmake ./percona-binlog-server --preset ${BUILD_PRESET}
```

###### Building Main Application

```bash
cmake --build ./percona-binlog-server-build-${BUILD_PRESET} --parallel
```

###### Main Application binary

The result binary can be found under the following path `ws/percona-binlog-server-build-${BUILD_PRESET}/binlog_server`

## Usage

### Command line arguments

Please run
```bash
./binlog_server version
./binlog_server fetch <json_config_file>
./binlog_server pull <json_config_file>
./binlog_server list <json_config_file>
./binlog_server search_by_timestamp <json_config_file> <timestamp>
./binlog_server search_by_gtid_set <json_config_file> <gtid_set>
./binlog_server purge_binlogs <json_config_file> <binlog_name>
```
where
`<json_config_file>` is a path to a JSON configuration file (described below),
`<timestamp>` is a valid timestamp in ISO format (e.g. `2026-02-10T14:30:00`),
`<gtid_set>` is a valid gtid set (e.g. `11111111-aaaa-1111-aaaa-111111111111:1:3, 22222222-bbbb-2222-bbbb-222222222222:1-6`),
`<binlog_name>` is a valid binlog file name without path (e.g. `binlog.000001`).

### Operation modes

Percona Binary Log Server utility can operate in seven modes:
- 'version'
- 'list'
- 'search_by_timestamp'
- 'search_by_gtid_set'
- 'fetch'
- 'pull'
- 'purge_binlogs'

#### 'version' operation mode

In this mode the utility simply prints its current [semantic version](https://en.wikipedia.org/wiki/Software_versioning) (embedded into the binary) to the standard output and exits with "success" (`0`) exit code.
For instance,
```bash
./binlog_server version
```
may print
```
0.5.0
```

#### 'list' operation mode

In this mode the utility requires no extra parameters apart from the config file name and will print to the standard output the complete list of binlog files stored in the Binary Log Server data directory in their creation order.
Along with the file name the output will also return its current size in bytes, timestamps, URI and optional initial / added GTIDs (when the replication is configured to use GTID mode).
For instance,
```bash
./binlog_server list config.json
```
may print
```json
{
  "status": "success",
  "result": [
    {
      "name": "binlog.000001",
      "size": 134217728,
      "uri": "s3://binsrv-bucket/storage/binlog.000001",
      "min_timestamp": "2026-02-09T17:22:01",
      "max_timestamp": "2026-02-09T17:22:08",
      "previous_gtids": "",
      "added_gtids": "11111111-aaaa-1111-aaaa-111111111111:1-123456",
      "encryption": {
        "file_key_envelope": {
          "kek_id": "beta",
          "data_hex": "A4F6F06C40C44538BB9DE0A468D1708A",
          "iv_hex": "52A9AF1A96B5ACB05F6FD720",
          "tag_hex": "000102030405060708090A0B0C0D0E0F"
        },
        "file_data_envelope": {
          "cipher": "AES-128-CTR",
          "iv_hex": "4515D10B1607C71C6CA883B052A9AF1A"
        }
      }
    },
    {
      "name": "binlog.000002",
      "size": 134217728,
      "uri": "s3://binsrv-bucket/storage/binlog.000002",
      "min_timestamp": "2026-02-09T17:22:08",
      "max_timestamp": "2026-02-09T17:22:09",
      "previous_gtids": "11111111-aaaa-1111-aaaa-111111111111:1-123456",
      "added_gtids": "11111111-aaaa-1111-aaaa-111111111111:123457-246912",
      "encryption": {
        "file_key_envelope": {
          "kek_id": "beta",
          "data_hex": "BB9DE0A468D1708AA4F6F06C40C44538",
          "iv_hex": "ACB05F6FD72052A9AF1A96B5",
          "tag_hex": "000102030405060708090A0B0C0D0E0F"
        },
        "file_data_envelope": {
          "cipher": "AES-128-CTR",
          "iv_hex": "6CA883B052A9AF1A4515D10B1607C71C"
        }
      }
    }
  ]
}
```
If an error occurs,
```json
{
  "status": "error",
  "message": "<reason>"
}
```
Unlike the `search_by_timestamp` and `search_by_gtid_set` subcommands, instead of reporting an error when the storage is empty, the `list` returns '"status": "success"' with an empty 'result' array.

#### 'search_by_timestamp' operation mode

In this mode the utility requires one additional command line parameter `<timestamp>` and will print to the standard output the list of binlog files stored in the Binary Log Server data directory that have at least one event whose timestamp is less or equal to the provided `<timestamp>`.
Along with the file name the output will also return its current size in bytes, timestamps, URI and optional initial / added GTIDs (when the replication is configured to use GTID mode).
For instance,
```bash
./binlog_server search_by_timestamp config.json 2026-02-10T14:30:00
```
may print
```json
{
  "status": "success",
  "result": [
    {
      "name": "binlog.000001",
      "size": 134217728,
      "uri": "s3://binsrv-bucket/storage/binlog.000001",
      "min_timestamp": "2026-02-09T17:22:01",
      "max_timestamp": "2026-02-09T17:22:08",
      "previous_gtids": "",
      "added_gtids": "11111111-aaaa-1111-aaaa-111111111111:1-123456"
    },
    {
      "name": "binlog.000002",
      "size": 134217728,
      "uri": "s3://binsrv-bucket/storage/binlog.000002",
      "min_timestamp": "2026-02-09T17:22:08",
      "max_timestamp": "2026-02-09T17:22:09",
      "previous_gtids": "11111111-aaaa-1111-aaaa-111111111111:1-123456",
      "added_gtids": "11111111-aaaa-1111-aaaa-111111111111:123457-246912"
    }
  ]
}
```
If an error occurs,
```json
{
  "status": "error",
  "message": "<reason>"
}
```
The `<reason>` may be one of the following (but not limited to):
- `Invalid timestamp format`
- `Binlog storage is empty`
- `Timestamp is too old`

#### 'search_by_gtid_set' operation mode

In this mode the utility requires one additional command line parameter `<gtid_set>` and will print to the standard output the minimal set of binlog files stored in the Binary Log Server data directory required to cover the specified GTID set `<gtid_set>`. This operation makes sense only when the storage we are querying was created in GTID-based replication mode.
Along with the file name the output will also return its current size in bytes, timestamps, URI and optional initial / added GTIDs.
For instance,
```bash
./binlog_server search_by_gtid_set config.json 11111111-aaaa-1111-aaaa-111111111111:10-20
```
may print
```json
{
  "status": "success",
  "result": [
    {
      "name": "binlog.000001",
      "size": 134217728,
      "uri": "s3://binsrv-bucket/storage/binlog.000001",
      "min_timestamp": "2026-02-09T17:22:01",
      "max_timestamp": "2026-02-09T17:22:08",
      "previous_gtids": "",
      "added_gtids": "11111111-aaaa-1111-aaaa-111111111111:1-123456"
    }
  ]
}
```
whereas
```bash
./binlog_server search_by_gtid_set config.json 11111111-aaaa-1111-aaaa-111111111111:100000-100001:200000-200001
```
may print
```json
{
  "status": "success",
  "result": [
    {
      "name": "binlog.000001",
      "size": 134217728,
      "uri": "s3://binsrv-bucket/storage/binlog.000001",
      "min_timestamp": "2026-02-09T17:22:01",
      "max_timestamp": "2026-02-09T17:22:08",
      "previous_gtids": "",
      "added_gtids": "11111111-aaaa-1111-aaaa-111111111111:1-123456"
    },
    {
      "name": "binlog.000002",
      "size": 134217728,
      "uri": "s3://binsrv-bucket/storage/binlog.000002",
      "min_timestamp": "2026-02-09T17:22:08",
      "max_timestamp": "2026-02-09T17:22:09",
      "previous_gtids": "11111111-aaaa-1111-aaaa-111111111111:1-123456",
      "added_gtids": "11111111-aaaa-1111-aaaa-111111111111:123457-246912"
    }
  ]
}
```

If an error occurs,
```json
{
  "status": "error",
  "message": "<reason>"
}
```
The `<reason>` may be one of the following (but not limited to):
- `cannot parse GTID set`
- `Binlog storage is empty`
- `The specified GTID set cannot be covered`
- `GTID set search is not supported in storages created in position-based replication mode`

#### 'fetch' operation mode

In this mode the utility tries to connect to a remote MySQL server, switch connection to replication mode and read events from all available binary logs already stored on the server. After reading the very last event, the utility gracefully disconnects and exits.
Any error (network issues, server down, out of space, etc) encountered in this mode results in immediate termination of the program making sure that storage is left in consistent state.

#### 'pull' operation mode

In this mode the utility continuously tries to connect to a remote MySQL server / switch to replication mode and read binary log events. After reading the very last one, the utility does not close the connection immediately but instead waits for `<connection.read_timeout>` seconds for the server to generate more events. If this period of time elapses, the utility closes the MySQL connection and enters the `idle` mode. In this mode it just waits for `<replication.idle_time>` seconds in disconnected state. After that another reconnection attempt is made and everything starts from the beginning.
Any network-related error (network issues, server down, etc) encountered in this mode does not result in immediate termination of the program. Instead, another reconnection attempt is made. More serious errors (like out of space, etc.) cause program termination.
In parallel with pulling events from the upstream MySQL server, `pull` mode also exposes a MySQL-compatible listener on `<replication_source.port>` so that downstream `mysqlbinlog --read-from-remote-server` sessions and real MySQL replicas (position-based, see the `<replication_source>` section below) can dump binary log events from the utility.

#### 'purge_binlogs' operation mode

In this mode the utility requires one additional command line parameter `<binlog_name>` and will remove every binlog file with sequence number less than or equal to the one extracted from the `<binlog_name>`. Specifying binlog name which is currently being written to (the most recent one) is not allowed.
For instance, if the storage currently has
```
binlog.000001
binlog.000002
binlog.000003
```
invoking
```bash
./binlog_server purge_binlogs config.json binlog.000002
```
will delete
```
binlog.000001
binlog.000002
```
and only
```
binlog.000003
```
will remain in the storage.
The utility will return
```json
{
  "status": "success",
  "result": [
    {
      "name": "binlog.000001",
      "size": 134217728,
      "uri": "s3://binsrv-bucket/storage/binlog.000001",
      "min_timestamp": "2026-02-09T17:22:01",
      "max_timestamp": "2026-02-09T17:22:08",
      "previous_gtids": "",
      "added_gtids": "11111111-aaaa-1111-aaaa-111111111111:1-123456"
    },
    {
      "name": "binlog.000002",
      "size": 134217728,
      "uri": "s3://binsrv-bucket/storage/binlog.000002",
      "min_timestamp": "2026-02-09T17:22:08",
      "max_timestamp": "2026-02-09T17:22:09",
      "previous_gtids": "11111111-aaaa-1111-aaaa-111111111111:1-123456",
      "added_gtids": "11111111-aaaa-1111-aaaa-111111111111:123457-246912"
    }
  ]
}
```

If an error occurs,
```json
{
  "status": "error",
  "message": "<reason>"
}
```
The `<reason>` may be one of the following (but not limited to):
- `binlog composite name is too short`
- `cannot purge: binlog storage is empty`
- `cannot purge: target binlog name has a different base name than the binlog records in the storage`
- `cannot purge: target binlog name is not present in the storage`
- `cannot purge: target is the current tail binlog file; at least one binlog file must remain in the storage to preserve the resume position`

The logic of the `purge_binlogs` will try to do its best and delete all the files in the range. However, if an error occurs in the middle of this group delete operation, already deleted files cannot be restored. In this case we will return a result with the `status` key equal to `warning`, the `result` key that includes all the records of the files we were trying to delete and `message` key set to a description of what went wrong during this group delete operation.
For instance,
```json
{
  "status": "warning",
  "result": [
    {
      "name": "binlog.000001",
      "size": 134217728,
      "uri": "s3://binsrv-bucket/storage/binlog.000001",
      "min_timestamp": "2026-02-09T17:22:01",
      "max_timestamp": "2026-02-09T17:22:08",
      "previous_gtids": "",
      "added_gtids": "11111111-aaaa-1111-aaaa-111111111111:1-123456"
    },
    {
      "name": "binlog.000002",
      "size": 134217728,
      "uri": "s3://binsrv-bucket/storage/binlog.000002",
      "min_timestamp": "2026-02-09T17:22:08",
      "max_timestamp": "2026-02-09T17:22:09",
      "previous_gtids": "11111111-aaaa-1111-aaaa-111111111111:1-123456",
      "added_gtids": "11111111-aaaa-1111-aaaa-111111111111:123457-246912"
    }
  ],
  "message": "cannot delete binlog.000001"
}
```
These responses with `status` set to `warning` can be considered as an indicator of partial success.

Please also notice that running the utility in the `purge_binlogs` mode on a certain storage (identified by an absolute path in the case of the 'file' storage backend or by a bucket + virtual folder pair in the case of the s3 storage backend) while another instance is fetching / pulling data to the same storage may cause data corruption and should be avoided. At the same time running the utility in the `purge_binlogs` mode on one storage and having another instance of the process (even running on the same host) fetching / pulling data to another storage is an absolutely legitimate operation.

### JSON Configuration file

The Percona Binary Log Server configuration file has the following format.
```json
{
  "instance": {
    "local_settings_path": "/var/lib/pbs"
  },
  "logger": {
    "level": "info",
    "file": "binsrv.log"
  },
  "connection": {
    "host": "127.0.0.1",
    "port": 3306,
    "user": "rpl_user",
    "password": "rpl_password",
    "connect_timeout": 20,
    "read_timeout": 60,
    "write_timeout": 60,
    "ssl": {
      "mode": "verify_identity",
      "ca": "/etc/mysql/ca.pem",
      "capath": "/etc/mysql/cadir",
      "crl": "/etc/mysql/crl-client-revoked.crl",
      "crlpath": "/etc/mysql/crldir",
      "cert": "/etc/mysql/client-cert.pem",
      "key": "/etc/mysql/client-key.pem",
      "cipher": "ECDHE-RSA-AES128-GCM-SHA256"
    },
    "tls": {
      "ciphersuites": "TLS_AES_256_GCM_SHA384",
      "version": "TLSv1.3"
    }
  },
  "replication": {
    "server_id": 42,
    "idle_time": 10,
    "verify_checksum": true,
    "mode": "gtid",
    "rewrite": {
      "base_file_name": "binlog",
      "file_size": "128M"
    }
  },
  "replication_source": {
    "port": 3307,
    "server_id": 142,
    "server_uuid": "00000000-0000-0000-0000-00000000008e",
    "read_timeout": 60,
    "write_timeout": 60,
    "require_secure_transport": true,
    "ssl": {
      "cert": "/etc/mysql/source-cert.pem",
      "key": "/etc/mysql/source-key.pem"
    },
    "auth_rsa_private_key": "/etc/mysql/source-rsa-private.pem",
    "authentication": {
      "user": "rpl_user",
      "password": "rpl_password",
      "plugin": "caching_sha2_password"
    }
  },
  "keyring": {
    "uri": "file:///var/lib/pbs/keyring/keyring_data.json"
  },
  "storage": {
    "backend": "s3",
    "uri": "https://key_id:secret@192.168.0.100:9000/binsrv-bucket/vault",
    "fs_buffer_directory": "/tmp/binsrv",
    "checkpoint_size": "128M",
    "checkpoint_interval": "30s",
    "encryption": {
      "format": "generic",
      "kek_id": "alpha",
      "cipher": "AES-256-CTR"
    }
  },
  "telemetry": {
    "enabled": true,
    "path": "/usr/local/percona/telemetry/pbs",
    "grace_interval": "5m",
    "scrape_interval": "1d",
    "history_keep_interval": "7d"
  }
}
```

#### \<instance\> section
This mandatory section identifies the Percona Binary Log Server instance and points to its node-local state.
- `<instance.local_settings_path>` - a path to a writable local directory (which must already exist and be a directory, or a symbolic link to one) where the utility keeps per-instance state. When several Binary Log Server instances run on the same host, give each one its own `local_settings_path` so that they do not share instance-local state. On the first run of any mode that reads the configuration file (`fetch`, `pull`, `list`, `search_by_timestamp`, `search_by_gtid_set`, `purge_binlogs`) the utility generates a stable instance identifier and stores it in an `instance_id` file inside this directory; subsequent runs reuse it (a missing or malformed `instance_id` file is regenerated).

#### \<logger\> section
- `<logger.level>` sets the minimum severity of the log messages that user want to appear in the log output, can be one of the `trace` / `debug` / `info` / `warning` / `error` / `fatal`  (explained below).
- `<logger.file>` can be either a path to a file on a local filesystem to which all log messages will be written or an empty string `""` meaning that all the output will be made to console (`STDOUT`).

##### Logger message severity levels

Each message written to the log has the `severity` level associated with it.
Currently we use the following mapping:
- `fatal` - currently not used,
- `error` - used for printing messages coming from caught exceptions,
- `warning` - currently not used,
- `info` - primary log severity level used mostly to indicate progress (configuration file read, storage created, connection established, etc.); messages at this level are not written for every individual binary log event and this is the recommended level for production use,
- `debug` - used to print function names from caught exceptions and to print a short line for every binary log event received from the MySQL server / sent to a replica,
- `trace` - used to print source file name / line number / position from caught exceptions and to print the data from parsed binary log events and their raw data (hex dumps).

#### \<connection\> section
- `<connection.host>` - MySQL server host name (e.g. `127.0.0.1`, `192.168.0.100`, `dbsrv.mydomain.com`, etc.). Please do not use `localhost` here as it will be interpreted differently by the `libmysqlclient` and will instruct the library to use Unix socket file for connection instead of TCP protocol - use `127.0.0.1` instead (see [this page](https://dev.mysql.com/doc/c-api/8.0/en/mysql-real-connect.html) for more details).
- `<connection.port>` - MySQL server port (e.g. `3306` - the default MySQL server port).
- `<connection.dns_srv_name>` - the name of a DNS SRV record that determines the candidate hosts to use for establishing a connection to a MySQL server ([--dns-srv-name](https://dev.mysql.com/doc/refman/8.4/en/mysql-command-options.html#option_mysql_dns-srv-name) `mysql` utility command line option)
- `<connection.user>` - the name of the MySQL user that has [REPLICATION SLAVE](https://dev.mysql.com/doc/refman/8.0/en/replication-howto-repuser.html) privilege.
- `<connection.password>` - the password for this MySQL user.
- `<connection.connect_timeout>` - the number of seconds the MySQL client library will wait to establish a connection with a remote host.
- `<connection.read_timeout>` - the number of seconds the MySQL client library will wait to read data from a remote server (this parameter may affect the responsiveness of the program to graceful termination - see below).
- `<connection.write_timeout>` - the number of seconds the MySQL client library will wait to write data to a remote server.

Note: you should specify either `<connection.host>` / `<connection.port>` pair or single `<connection.dns_srv_name>`.

#### \<connection.ssl\> optional section
- `<connection.ssl.mode>` - specifies the desired security state of the connection to the MySQL server, can be one of the `disabled` / `preferred` / `required` / `verify_ca` / `verify_identity` ([--ssl-mode](https://dev.mysql.com/doc/refman/8.4/en/connection-options.html#option_general_ssl-mode) `mysql` utility command line option).
- `<connection.ssl.ca>` (optional) - specifies the file that contains the list of trusted SSL Certificate Authorities ([--ssl-ca](https://dev.mysql.com/doc/refman/8.4/en/connection-options.html#option_general_ssl-ca) `mysql` utility command line option).
- `<connection.ssl.capath>` (optional) - specifies the directory that contains trusted SSL Certificate Authority certificate files (an equivalent of the [--ssl-capath](https://dev.mysql.com/doc/refman/8.4/en/connection-options.html#option_general_ssl-capath) `mysql` utility command line option).
- `<connection.ssl.crl>` (optional) - specifies the file that contains certificate revocation lists ([--ssl-crl](https://dev.mysql.com/doc/refman/8.4/en/connection-options.html#option_general_ssl-crl) `mysql` utility command line option).
- `<connection.ssl.crlpath>` (optional) - specifies the directory that contains certificate revocation-list files (an equivalent of the [--ssl-crlpath](https://dev.mysql.com/doc/refman/8.4/en/connection-options.html#option_general_ssl-crlpath) `mysql` utility command line option).
- `<connection.ssl.cert>` (optional) - specifies the file that contains a X.509 client certificate ([--ssl-cert](https://dev.mysql.com/doc/refman/8.4/en/connection-options.html#option_general_ssl-cert) `mysql` utility command line option).
- `<connection.ssl.key>` (optional) - specifies the file that contains the private key associated with the `<connection.ssl.cert>` ([--ssl-key](https://dev.mysql.com/doc/refman/8.4/en/connection-options.html#option_general_ssl-key) `mysql` utility command line option).
- `<connection.ssl.cipher>` (optional) - specifies the list of permissible ciphers for connection encryption ([--ssl-cipher](https://dev.mysql.com/doc/refman/8.4/en/connection-options.html#option_general_ssl-cipher) `mysql` utility command line option).

#### \<connection.tls\> optional section
- `<connection.tls.ciphersuites>` (optional) - specifies the list of permissible TLSv1.3 cipher suites for encrypted connections ([--tls-ciphersuites](https://dev.mysql.com/doc/refman/8.4/en/connection-options.html#option_general_tls-ciphersuites) `mysql` utility command line option).
- `<connection.tls.version>` (optional) - specifies the list of permissible TLS protocols for encrypted connections ([--tls-version](https://dev.mysql.com/doc/refman/8.4/en/connection-options.html#option_general_tls-version) `mysql` utility command line option).

#### \<replication\> section
- `<replication.server_id>` - specifies the server ID that the utility will be using when connecting to a remote MySQL server (similar to [--connection-server-id](https://dev.mysql.com/doc/refman/8.0/en/mysqlbinlog.html#option_mysqlbinlog_connection-server-id) `mysqlbinlog` command line option). This is only the id presented to the upstream source; the id advertised to downstream replicas is a separate setting, see `<replication_source.server_id>`.
- `<replication.idle_time>` - the number of seconds the utility will spend in disconnected mode between reconnection attempts.
- `<replication.verify_checksum>` - a boolean value which specifies whether the utility should verify event checksums.
- `<replication.mode>` - the replication mode, can be either `position` for position-based replication or `gtid` for GTID-based replication. `gtid` mode requires the `<replication.rewrite>` section to be present.

#### \<replication.rewrite\> section
This section must be present when `<replication.mode>` is set to `gtid` and must be absent when it is set to `position`. In this mode the utility will not split binlog events the same way as they were on the original MySQL server. Instead, it will generate its own binlog file name sequence (based on the `<replication.rewrite.base_file_name>`) and will change to a new binary log file when the size of the previous one reaches the specified value (`<replication.rewrite.file_size>`). In addition, every run of the utility starts a new binary log file (see [Resuming previous operation](#resuming-previous-operation)). Also, please notice that currently the utility can properly operate in 'rewrite' mode only when all binlog events received from the MySQL server have checksums (were generated on a server that had '@@global.binlog_checksum' set to 'CRC32').
- `<replication.rewrite.base_file_name>` - the base name of the generated binlog file names in the "rewrite" mode. E.g. `rewritten_binlog` will cause `rewritten_binlog.000001`, `rewritten_binlog.000002`, etc. file names to be generated. When the storage is not empty, this value must match the base name of the binlog files already present in it (otherwise the utility will refuse to operate on this storage). E.g. when continuing to use a storage created in `gtid` mode by an older version of the utility that did not require the "rewrite" mode, this parameter must be set to the base name of the binlog files from the original MySQL server (like `binlog`).
- `<replication.rewrite.file_size>` - the maximum individual binlog file size after reaching which the utility will switch to a new one (a binlog file may also be smaller, as every run of the utility starts a new one, see [Resuming previous operation](#resuming-previous-operation)). The value is expected to be a string containing an integer followed by an optional suffix 'K' / 'M' / 'G' / 'T' / 'P', e.g. /\d+\[KMGTP\]?/. The minimal allowed value of this parameter is `1024` bytes.

#### \<replication_source\> section
This mandatory section configures the built-in MySQL-compatible listener the utility exposes in `pull` mode so that downstream replicas can dump binary log events from it (the utility acts as a replication source). Although the listener is started only in `pull` mode, this section must be present and valid in every mode that reads the configuration file.

Two kinds of client are supported today:
- `mysqlbinlog --read-from-remote-server` in both one-shot and `--stop-never` modes. Just like MySQL Server, the utility closes the connection at the end of the last binary log file (non-blocking dump) when `COM_BINLOG_DUMP` has the `BINLOG_DUMP_NON_BLOCK` flag set or carries server id `0` (e.g. `mysqlbinlog --stop-never --connection-server-id=0`). The server id sent by the client is never used to filter events: filtering by server id (`mysqlbinlog --server-id=N`) is done on the client side.
- A real MySQL server configured as a position-based replica via `CHANGE REPLICATION SOURCE TO ... SOURCE_AUTO_POSITION=0, SOURCE_LOG_FILE=..., SOURCE_LOG_POS=...` followed by `START REPLICA`. The listener answers the SQL statements a real replica's I/O thread issues before `COM_BINLOG_DUMP` (clock-skew probe, server id / uuid / gtid-mode queries, heartbeat negotiation, checksum negotiation, replica uuid, `COM_REGISTER_SLAVE`) using the values from `<replication_source.server_id>`, `<replication_source.server_uuid>` and the actual mode of the backing storage. GTID-based replicas (`SOURCE_AUTO_POSITION=1`) are not supported yet.

- `<replication_source.port>` - the TCP port on which the utility listens for incoming replica connections (must be greater than `0`).
- `<replication_source.server_id>` - the server ID the listener returns for `SELECT @@GLOBAL.SERVER_ID` to downstream MySQL replicas. Independent from `<replication.server_id>` so the utility can present different identities to the upstream source and to the downstream replicas. Downstream replicas abort their I/O thread on loop detection if this value matches their own `server-id`, so pick a value distinct from every downstream.
- `<replication_source.server_uuid>` - the UUID the listener returns for `SELECT @@GLOBAL.SERVER_UUID` to downstream MySQL replicas. Must be in the canonical 8-4-4-4-12 hex form (e.g. `00000000-0000-0000-0000-00000000008e`); other shapes are rejected at configuration load time. Must not collide with any downstream replica's own `@@GLOBAL.SERVER_UUID` for the same anti-loop reason as `<replication_source.server_id>`. The value the listener reports for `SELECT @@GLOBAL.GTID_MODE` is not configured here - it is derived from the actual mode of the backing storage (`OFF` for a position-mode storage, `ON` for a gtid-mode storage), so operators cannot accidentally advertise a mode the storage cannot serve.
- `<replication_source.read_timeout>` - the number of seconds the utility will wait to read data from a connected replica before treating the connection as timed out (must be greater than `0`).
- `<replication_source.write_timeout>` - the number of seconds the utility will wait to write data to a connected replica before treating the connection as timed out (must be greater than `0`).
- `<replication_source.require_secure_transport>` - when `true`, the listener requires secure transport and `<replication_source.ssl>` must be present. Its `cert` and `key` values must not be empty. When `false`, the SSL section is not required.
- `<replication_source.auth_rsa_private_key>` (optional) - the path to a PEM file with the RSA private key used by the `caching_sha2_password` full authentication: replicas connecting over an unencrypted connection send their password encrypted with the corresponding RSA public key (e.g. specified via the `--server-public-key-path` mysql client option or the `SOURCE_PUBLIC_KEY_PATH` option of the `CHANGE REPLICATION SOURCE TO` statement). If not specified, full authentication is not available and such replicas are denied access. When `<replication_source.require_secure_transport>` is `false`, this value, if present, must not be an empty string. Alternatively, replicas may request the public key from the listener (e.g. via the `--get-server-public-key` mysql client option or the `GET_SOURCE_PUBLIC_KEY = 1` option of the `CHANGE REPLICATION SOURCE TO` statement) - in this case the public component is extracted from the configured RSA private key and sent to the replica in PEM format. Please notice that over an unencrypted connection the received public key cannot be verified by the replica, so providing it locally is the more secure option.

#### \<replication_source.ssl\> section
TLS certificate configuration for the built-in listener. Required when `<replication_source.require_secure_transport>` is `true`.
- `<replication_source.ssl.cert>` - path to the PEM-encoded TLS certificate presented by the listener (must not be empty).
- `<replication_source.ssl.key>` - path to the PEM-encoded private key for the certificate (must not be empty).

#### \<replication_source.authentication\> section
Credentials the built-in listener accepts from downstream replicas.
- `<replication_source.authentication.user>` - the MySQL account name a downstream replica must present to log in to the listener (must not be empty).
- `<replication_source.authentication.password>` - the password associated with that account (must not be empty).
- `<replication_source.authentication.plugin>` - the client authentication plugin the listener advertises. Only `caching_sha2_password` is supported today; other values are rejected at configuration load time.

#### \<keyring\> section
This is an optional section that specifies keyring configuration parameters. It must be present if the storage has at least one encrypted binlog file.
- `<keyring.uri>` - specifies location of the keyring JSON data file (currently only 'file://' scheme is supported meaning that the file should be taken from the local file system from the path specified in this URI, e.g. `file:///var/lib/pbs/keyring/keyring_data.json`).

#### \<storage\> section
- `<storage.backend>` - the type of the storage where the received binary logs should be stored:
  - `file` - local filesystem
  - `s3` - `AWS S3` or `S3`-compatible server (MinIO, etc.)
- `<storage.uri>` - specifies the location (either local or remote) where the received binary logs should be stored
- `<storage.fs_buffer_directory>` (optional) - specifies the location on the local filesystem where partially downloaded binlog files should be stored. If not specified, a unique subdirectory under the default OS temporary directory (e.g. `/tmp` on Linux) will be created and used. This auto-created directory is automatically removed when the server exits. If you set this parameter explicitly, the directory is never deleted automatically. This parameter is meaningful only for non-`file` storage backends.
- `<storage.checkpoint_size>` (optional) - specifies data portion size after receiving which backend storage should flush its internal buffers and write received binlog data permanently. If not set or set to zero, checkpointing by size will be disabled. The value is expected to be a string containing an integer followed by an optional suffix 'K' / 'M' / 'G' / 'T' / 'P', e.g. /\d+\[KMGTP\]?/:
  - 'no suffix' (e.g. "42") means no multiplier, the size will be interpreted in bytes ('42 * 1' bytes)
  - 'K' (e.g. "42K") means '2^10' multiplier ('42 * 1024' bytes)
  - 'M' (e.g. "42M") means '2^20' multiplier ('42 * 1048576' bytes)
  - 'G' (e.g. "42G") means '2^30' multiplier ('42 * 2^30' bytes)
  - 'T' (e.g. "42T") means '2^40' multiplier ('42 * 2^40' bytes)
  - 'P' (e.g. "42P") means '2^50' multiplier ('42 * 2^50' bytes)
- `<storage.checkpoint_interval>` (optional) - specifies time interval after achieving which backend storage should flush its internal buffers and write received binlog data permanently. If not set or set to zero, checkpointing by time interval will be disabled. The value is expected to be a string containing an integer followed by an optional suffix 's' / 'm' / 'h' / 'd' , e.g. /\d+\[smhd\]?/:
  - 'no suffix' (e.g. "42")  or 's' (e.g. "42s") means seconds
  - 'm' (e.g. "42m") means minutes ('42 * 60' seconds)
  - 'h' (e.g. "42h") means hours ('42 * 60 * 60' seconds)
  - 'd' (e.g. "42d") means days ('42 * 60 * 60 * 24' seconds)

##### Storage consistency checks

When the Binlog Server process is not properly shut down (killed, crashed, power loss), the storage may be left in an inconsistent state. Every time the storage is opened, the following hierarchy of sources of truth is used to check it:
1. `binlog.index` defines the set of binlog files in the storage. Only objects that are known to be left after an interrupted operation of the Binlog Server are treated as garbage:
   - the binlog data file (and its metadata file) that follows the last binlog file listed in `binlog.index` - left after an interrupted binlog rotation;
   - binlog data / metadata files with the same base name as the first binlog file listed in `binlog.index` and a smaller sequence number - left after an interrupted purge;
   - if `binlog.index` does not exist, a single binlog data file (and its metadata file) - left after an interrupted creation of the very first binlog file;
   - temporary objects (`*.tmp`) left after interrupted writes.

   Any other object not listed in `binlog.index` (including objects not created by the Binlog Server) makes the storage inconsistent.
2. The binlog metadata file (`<binlog name>.json`) defines the size of the binlog data file. If the most recent binlog data file is bigger than recorded in its metadata, it is truncated to the recorded size.

In the `fetch`, `pull` and `purge_binlogs` modes, the storage is fixed accordingly (garbage objects are removed after the whole storage has been checked) and the operation continues. The operation fails if the storage cannot be fixed automatically: a binlog file listed in `binlog.index` has no data file or no valid metadata file, a binlog data file is smaller than recorded in its metadata, the size mismatch is found in a binlog file that is not the most recent one, the storage contains an object not listed in `binlog.index` that is not garbage, or `binlog.index` is missing while the storage contains anything but a single binlog file. Nothing is removed from a storage that cannot be fixed. Please notice that these fixes are not safe to perform while another instance is fetching / pulling data to the same storage (see the note about the `purge_binlogs` mode above).

In the `list`, `search_by_timestamp` and `search_by_gtid_set` modes, the storage is never modified, and any inconsistency found is ignored: these modes typically run as a second, read-only process just to inspect the storage, so the JSON response reflects whatever is on disk at the time, as-is (if `binlog.index` is missing while the storage contains anything but a single binlog file, the storage is considered empty).

##### Storage URI format

- When `<storage.backend>` is set to `file`, `<storage.uri>` must be `file://...`.
- When `<storage.backend>` is set to `s3`, `<storage.uri>` can be either:
  - `s3://...` for `AWS S3`,
  - `http://...` or `https://...` for `S3`-compatible services.

###### Local filesystem storage URIs

In case of local filesystem, the URIs must have the following format.
`file://<local_fs_path>`, where `<local_fs_path>` is an absolute path on a local filesystem to a directory where downloaded binary log files must be stored. Relative paths are not supported. For instance, `file:///home/user/vault`.

Please notice 3 forward slashes `/` (2 from the protocol part `file://` and 1 from the absolute path).

###### AWS S3 storage URIs
In case of `AWS S3`, the URIs must have the following format.
`s3://[<access_key_id>:<secret_access_key>@]<bucket_name>[.<region>]/<path>`, where:
- `<access_key_id>` - the AWS key ID (the `<access_key_id>` / `<secret_access_key>` pair is optional),
- `<secret_access_key>`- the AWS secret access key (the `<access_key_id>` / `<secret_access_key>` pair is optional),
- `<bucket_name>` - the name of AWS S3 bucket in which the data must be stored,
- `<region>` - the name of the AWS region (e.g. `us-east-1`) where this bucket was created (optional, if omitted, it will be auto-detected),
- `<path>` - a virtual path (key prefix) inside the bucket under which all the binary log files will be stored.

Note: your `<secret_access_key>` along with alphanumeric characters (`[a-zA-Z0-9]`) may also include `+` and `/` and because it needs to be inserted into the `userinfo` part of the URI, it is necessary to perform URL-encoding of selected special characters: `/` needs to be transformed into `%2F`, `+` can be left as is.

In case of `S3`-compatible service with custom endpoint, the URIs must have the following format.
`http[s]://[<access_key_id>:<secret_access_key>@]<host>[:<port>]/<bucket_name>/<path>`, where:
- `<host>` - either a host name or an IP address of an `S3`-compatible server,
- `<port>` - the port of an `S3`-compatible server to connect to (optional, if omitted, it will be either 80 or 443, depending on the URI scheme: HTTP or HTTPS).
Please notice that in this case `<bucket_name>` must be specified as the very first segment of the URI path.

For example:
- `s3://binsrv-bucket/vault` - no AWS credentials specified, `binsrv-bucket` bucket must be publicly write-accessible, the region will be auto-detected, `/vault` will be the virtual directory.
- `s3://binsrv-bucket.us-east-1/vault` - no AWS credentials specified, `binsrv-bucket` bucket must be publicly write-accessible, the bucket must be created in the `us-east-1` region, `/vault` will be the virtual directory.
- `s3://key_id:secret@binsrv-bucket.us-east-1/vault` - `key_id` will be used as `AWS_ACCESS_KEY_ID`, `secret` will be used as `AWS_SECRET_ACCESS_KEY`, `binsrv-bucket` will be the name of the bucket, the bucket must be created in the `us-east-1` region, `/vault` will be the virtual directory.
- `http://key_id:secret@localhost:9000/binsrv-bucket/vault` - `key_id` will be used as `AWS_ACCESS_KEY_ID`, `secret` will be used as `AWS_SECRET_ACCESS_KEY`, `binsrv-bucket` will be the name of the bucket, `/vault` will be the virtual directory, `localhost:9000` will be the custom endpoint of the `S3`-compatible server, the connection will be established via non-secure HTTP protocol.
- `https://key_id:secret@192.168.0.100:9000/binsrv-bucket/vault` - `key_id` will be used as `AWS_ACCESS_KEY_ID`, `secret` will be used as `AWS_SECRET_ACCESS_KEY`, `binsrv-bucket` will be the name of the bucket, `/vault` will be the virtual directory, `192.168.0.100:9000` will be the custom endpoint of the `S3`-compatible server, the connection will be established via secure HTTPS protocol.

##### Checkpointing on S3
Please note that S3 API does not provide a way to append a portion of data to an existing object. Currently, in our S3 storage backend "append" operations are implemented as complete object overwrites meaning data re-uploads. Practically, if your typical binlog file size is '1G' and you set `<storage.checkpoint_size>` to '256M', you will upload '256M + 512M + 768M + 1024M = 2560M' (about 2.5 times more than your binlog file size in this example). So, keep balance between the value of this parameter and your typical binlog size. Similar concerns can be raised regarding enabling `<storage.checkpoint_interval>`.

#### \<storage.encryption\> section
If this section is present, then all the binlog data files will be encrypted before written to the storage.
- `<storage.encryption.format>` - specifies the encryption format (currently only `generic` is supported).
- `<storage.encryption.kek_id>` - specifies the ID of the key that must be used as a key-encryption-key (KEK). This ID must be present in the keyring.
- `<storage.encryption.cipher>` - specifies the data-encryption cipher name used for binlog data file encryption (e.g. `AES-256-CTR`). The cipher name specified here must be in `CTR` mode.

Please also notice that not all combinations of the `cipher` and KEK identified by `kek_id` are supported. For instance, if the cipher from the keyring record identified by `kek_id` is either `AES-NNN-ECB` or `AES-NNN-CBC`, then they can encrypt only file keys with lengths that are a multiple of `16` bytes. In other words, in this case it is OK for `<storage.encryption.cipher>` to be `XXX-128-CTR` or `XXX-256-CTR`, but not OK to be `XXX-192-CTR`.

##### Keyring file format
```json
{
  "version": 1,
  "keys": [
    {
      "id": "alpha",
      "cipher": "AES-128-ECB",
      "data_hex": "00112233445566778899AABBCCDDEEFF"
    },
    {
      "id": "beta",
      "cipher": "AES-256-GCM",
      "data_hex": "00112233445566778899AABBCCDDEEFFFFEEDDCCBBAA99887766554433221100"
    }
  ]
}
```
Keyring JSON file should represent a top-level JSON object with the following keys.
- `version` - currently should always be equal to `1`.
- `keys` - should be an array of objects with the following keys
  - `id` - a unique string identifier of the key in the keyring.
  - `cipher` - the name of the symmetric cipher which should be used with this key (e.g `AES-256-GCM`).
  - `data_hex` - key bytes in hex format (typically `16`, `24`, or `32` bytes, meaning `32`, `48`, or `64` characters)

Make sure that the mode of the `cipher` is one of the `ECB`, `CBC`, `CTR`, or `GCM`. Also, make sure that the key size identified from the cipher name matches the actual `data_hex` length (for instance, for `AES-256-GCM`, the key length should be `256` bits, meaning `32` bytes, meaning `64` hexadecimal characters).
The whole keyring file is validated when it is loaded: if any record is invalid (unsupported cipher, key size not matching the cipher, duplicate `id`), the keyring cannot be used at all, even if the invalid record is not the one referenced by `<storage.encryption.kek_id>` or by the existing encrypted binlog files. This makes mistakes (for instance, during key rotation) visible immediately rather than when the broken key is needed later.
As for the `algorithm` part of the cipher name, PBS has been tested with `AES`, `ARIA`, and `CAMELLIA`. However, other algorithms can be supported as well.

#### \<telemetry\> optional section
This optional section controls Percona telemetry reporting. When the section is omitted, telemetry is enabled. Telemetry is only produced in `pull` mode, which is the long-running one; the other modes never write telemetry. A write failure (for example, a missing or non-writable directory) is logged as a warning and never affects replication.
- `<telemetry.enabled>` (optional) - whether telemetry is produced (default `true`). Set to `false` to disable it.
- `<telemetry.path>` (optional) - the directory where telemetry reports are written (default `/usr/local/percona/telemetry/pbs`).
- `<telemetry.grace_interval>` (optional) - the delay between the start of the `pull` mode and the first report (default `5m`, permitted range `20s` .. `2d`).
- `<telemetry.scrape_interval>` (optional) - the interval between consecutive reports (default `1d`, permitted range `10s` .. `7d`).
- `<telemetry.history_keep_interval>` (optional) - how long reports written by this process are kept in `<telemetry.path>` before being removed (default `7d`, permitted range `1m` .. `7d`). Reports left in this directory by other processes are removed after `7d` regardless of this setting.

The interval values use the same format as `<storage.checkpoint_interval>` (an integer followed by an optional suffix 's' / 'm' / 'h' / 'd'). A value outside of its permitted range is clamped to the nearest bound.

Each report is a small JSON file containing the two mandatory fields `db_instance_id` (the stable instance identifier from `<instance.local_settings_path>`) and `pillar_version` (the PBS version), plus `uptime` (the number of whole seconds since PBS started, serialized as a JSON string).

### Resuming previous operation

Running the utility for the second time (in any mode) results in resuming streaming from the position at which the previous run finished.

In 'rewrite' mode every run of the utility starts a new binlog file in the storage (just like MySQL Server does after a restart) when it receives the first transaction, even if the last binlog file has not reached `<replication.rewrite.file_size>` yet. Binlog files with events in them are never appended to after the utility restarts, because the last one may already end with a `ROTATE` event (for instance, when the utility was killed in the middle of a binlog rotation or when the last binlog file was deleted manually). When the utility stops in a controlled way (in `fetch` mode, after receiving everything, after a timeout or after losing the connection; in either mode, upon graceful termination, see [Graceful termination](#graceful-termination)), it closes the binlog file it has been writing to with a `STOP` event (just like MySQL Server does upon a clean shutdown). The only exception is a newly created binlog file that has not received any complete transaction yet: it is left with no events in it and continued by the next run. However, after a crash, the binlog file that was the last one when the utility stopped may end without either a `ROTATE` or a `STOP` event. The only exception is the last binlog file without any events in it (left when the utility was killed right after creating it): it is continued instead, so that no empty binlog file is left in the middle of the storage. Reconnections to the MySQL server within the same run (in `pull` mode) keep writing to the current binlog file.

### Graceful termination

The user can request the utility operating in either `fetch` or `pull` mode to be gracefully terminated leaving storage in consistent state. For this, the utility sets custom handlers for the following POSIX signals.
- `SIGINT` - for processing `^C` in console.
- `SIGTERM` - for processing `kill <pid>`.

In 'rewrite' mode the binlog file the utility has been writing to is closed with a `STOP` event upon graceful termination (see [Resuming previous operation](#resuming-previous-operation) for the only exception).

Because of the synchronous nature of the binlog API from the MySQL client library, there still may be a delay between receiving the signal and reacting to it. Worst case scenario, user will have to wait for `<connection.read_timeout>` seconds (the value from the configuration) + 1 (the granularity of sleep intervals in the `idle` mode) seconds.

Please note that killing the program with `kill -9 <pid>` does not guarantee to flush all the internal file buffers / upload temporary data to a cloud storage and may result in losing some progress.

## Licensing

Percona is dedicated to **keeping open source open**. Whenever possible, we strive to include permissive licensing for both our software and documentation. For this project, we are using version 2 of the GNU General Public License (GPLv2).
