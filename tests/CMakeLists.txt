# Copyright (c) 2023-2024 Percona and/or its affiliates.
#
# This program is free software; you can redistribute it and/or modify
# it under the terms of the GNU General Public License, version 2.0,
# as published by the Free Software Foundation.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License, version 2.0, for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program; if not, write to the Free Software
# Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301  USA

find_package(Boost REQUIRED COMPONENTS unit_test_framework regex)

add_executable(byte_span_encoding_test byte_span_encoding_test.cpp)
target_include_directories(byte_span_encoding_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(byte_span_encoding_test
  PRIVATE
    binlog_server_compiler_flags
    binsrv::lib_util
    Boost::unit_test_framework
)
set_target_properties(byte_span_encoding_test PROPERTIES
  CXX_STANDARD_REQUIRED YES
  CXX_EXTENSIONS NO
)

add_executable(uuid_test uuid_test.cpp)
target_include_directories(uuid_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(uuid_test
  PRIVATE
    binlog_server_compiler_flags
    binsrv::lib_gtids
    Boost::unit_test_framework
)
set_target_properties(uuid_test PROPERTIES
  CXX_STANDARD_REQUIRED YES
  CXX_EXTENSIONS NO
)

add_executable(tag_test tag_test.cpp)
target_include_directories(tag_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(tag_test
  PRIVATE
    binlog_server_compiler_flags
    binsrv::lib_gtids
    Boost::unit_test_framework
)
set_target_properties(tag_test PROPERTIES
  CXX_STANDARD_REQUIRED YES
  CXX_EXTENSIONS NO
)

add_executable(gtid_test gtid_test.cpp)
target_include_directories(gtid_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(gtid_test
  PRIVATE
    binlog_server_compiler_flags
    binsrv::lib_gtids
    Boost::unit_test_framework
)
set_target_properties(gtid_test PROPERTIES
  CXX_STANDARD_REQUIRED YES
  CXX_EXTENSIONS NO
)

add_executable(gtid_set_test gtid_set_test.cpp)
target_include_directories(gtid_set_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(gtid_set_test
  PRIVATE
    binlog_server_compiler_flags
    binsrv::lib_gtids
    Boost::unit_test_framework
)
set_target_properties(gtid_set_test PROPERTIES
  CXX_STANDARD_REQUIRED YES
  CXX_EXTENSIONS NO
)

add_executable(event_test event_test.cpp)
target_include_directories(event_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(event_test
  PRIVATE
    binlog_server_compiler_flags
    binsrv::lib_gtids
    binsrv::lib_events
    Boost::unit_test_framework
    ZLIB::ZLIB
)
set_target_properties(event_test PROPERTIES
  CXX_STANDARD_REQUIRED YES
  CXX_EXTENSIONS NO
)

add_executable(heartbeat_log_v2_event_test heartbeat_log_v2_event_test.cpp)
target_include_directories(heartbeat_log_v2_event_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(heartbeat_log_v2_event_test
  PRIVATE
    binlog_server_compiler_flags
    binsrv::lib_gtids
    binsrv::lib_events
    Boost::unit_test_framework
    ZLIB::ZLIB
)
set_target_properties(heartbeat_log_v2_event_test PROPERTIES
  CXX_STANDARD_REQUIRED YES
  CXX_EXTENSIONS NO
)

add_executable(transaction_dependency_translator_test transaction_dependency_translator_test.cpp)
target_include_directories(transaction_dependency_translator_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(transaction_dependency_translator_test
  PRIVATE
    binlog_server_compiler_flags
    binsrv::lib_gtids
    binsrv::lib_events
    Boost::unit_test_framework
    ZLIB::ZLIB
)
set_target_properties(transaction_dependency_translator_test PROPERTIES
  CXX_STANDARD_REQUIRED YES
  CXX_EXTENSIONS NO
)

add_executable(cipher_context_test cipher_context_test.cpp)
target_include_directories(cipher_context_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cipher_context_test
  PRIVATE
    binlog_server_compiler_flags
    binsrv::lib_opensslpp
    Boost::unit_test_framework
)
set_target_properties(cipher_context_test PROPERTIES
  CXX_STANDARD_REQUIRED YES
  CXX_EXTENSIONS NO
)

add_executable(crypto_rnd_test crypto_rnd_test.cpp)
target_include_directories(crypto_rnd_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(crypto_rnd_test
  PRIVATE
    binlog_server_compiler_flags
    binsrv::lib_opensslpp
    Boost::unit_test_framework
)
set_target_properties(crypto_rnd_test PROPERTIES
  CXX_STANDARD_REQUIRED YES
  CXX_EXTENSIONS NO
)

add_executable(digest_context_test digest_context_test.cpp)
target_include_directories(digest_context_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(digest_context_test
  PRIVATE
    binlog_server_compiler_flags
    binsrv::lib_opensslpp
    Boost::unit_test_framework
)
set_target_properties(digest_context_test PROPERTIES
  CXX_STANDARD_REQUIRED YES
  CXX_EXTENSIONS NO
)

add_executable(evp_pkey_test evp_pkey_test.cpp)
target_include_directories(evp_pkey_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(evp_pkey_test
  PRIVATE
    binlog_server_compiler_flags
    binsrv::lib_opensslpp
    Boost::unit_test_framework
)
set_target_properties(evp_pkey_test PROPERTIES
  CXX_STANDARD_REQUIRED YES
  CXX_EXTENSIONS NO
)

add_executable(heartbeat_query_pattern_test heartbeat_query_pattern_test.cpp)
target_include_directories(heartbeat_query_pattern_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(heartbeat_query_pattern_test
  PRIVATE
    binlog_server_compiler_flags
    Boost::unit_test_framework
    Boost::regex
)
set_target_properties(heartbeat_query_pattern_test PROPERTIES
  CXX_STANDARD_REQUIRED YES
  CXX_EXTENSIONS NO
)

set(test_run_options --no_color_output)
add_test(NAME byte_span_encoding_test COMMAND byte_span_encoding_test ${test_run_options})
add_test(NAME uuid_test COMMAND uuid_test ${test_run_options})
add_test(NAME tag_test COMMAND tag_test ${test_run_options})
add_test(NAME gtid_test COMMAND gtid_test ${test_run_options})
add_test(NAME gtid_set_test COMMAND gtid_set_test ${test_run_options})
add_test(NAME event_test COMMAND event_test ${test_run_options})
add_test(NAME cipher_context_test COMMAND cipher_context_test ${test_run_options})
add_test(NAME crypto_rnd_test COMMAND crypto_rnd_test ${test_run_options})
add_test(NAME digest_context_test COMMAND digest_context_test ${test_run_options})
add_test(NAME evp_pkey_test COMMAND evp_pkey_test ${test_run_options})
add_test(NAME heartbeat_query_pattern_test COMMAND heartbeat_query_pattern_test ${test_run_options})
add_test(NAME heartbeat_log_v2_event_test COMMAND heartbeat_log_v2_event_test ${test_run_options})
add_test(NAME transaction_dependency_translator_test COMMAND transaction_dependency_translator_test ${test_run_options})
