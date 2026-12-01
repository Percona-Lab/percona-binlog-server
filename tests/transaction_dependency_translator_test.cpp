// Copyright (c) 2026 Percona and/or its affiliates.
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License, version 2.0,
// as published by the Free Software Foundation.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License, version 2.0, for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software
// Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301  USA

#include <stdexcept>

#define BOOST_TEST_MODULE TransactionDependencyTranslatorTests
// this include is needed as it provides the 'main()' function
// NOLINTNEXTLINE(misc-include-cleaner)
#include <boost/test/unit_test.hpp>

#include <boost/test/unit_test_suite.hpp>

#include <boost/test/tools/old/interface.hpp>

#include "binsrv/events/common_types.hpp"
#include "binsrv/events/transaction_dependency_translator.hpp"

namespace {

using seq_pair = binsrv::events::transaction_dependency_pair;

// emulates how collector_context drives the translator
class translator_fixture {
public:
  // artificial ROTATE event received from the remote server (apart from the
  // very first one in a connection)
  void start_remote_binlog() noexcept { translator_.start_remote_binlog(); }
  // new local binlog file started
  void start_local_binlog() noexcept { translator_.start_local_binlog(); }
  // (re)connection, 'last_local' is the last local sequence_number in the
  // storage
  void reconnect(binsrv::events::seq_no_t last_local) noexcept {
    translator_.continue_from(last_local);
  }

  seq_pair map(binsrv::events::seq_no_t remote_sequence_number,
               binsrv::events::seq_no_t remote_last_committed) {
    return translator_.map({.seq_no = remote_sequence_number,
                            .dependency = remote_last_committed});
  }

private:
  binsrv::events::transaction_dependency_translator translator_{};
};

constexpr binsrv::events::seq_no_t last_local_before_reconnection{5ULL};

} // anonymous namespace

BOOST_FIXTURE_TEST_CASE(ContiguousStreamKeepsDependencies, translator_fixture) {
  reconnect(0ULL);
  BOOST_CHECK(map(1ULL, 0ULL) == seq_pair(1ULL, 0ULL));
  BOOST_CHECK(map(2ULL, 0ULL) == seq_pair(2ULL, 0ULL));
  BOOST_CHECK(map(3ULL, 1ULL) == seq_pair(3ULL, 1ULL));
  BOOST_CHECK(map(4ULL, 3ULL) == seq_pair(4ULL, 3ULL));
}

BOOST_FIXTURE_TEST_CASE(RemoteRotationIsSynchronizationPoint,
                        translator_fixture) {
  reconnect(0ULL);
  BOOST_CHECK(map(1ULL, 0ULL) == seq_pair(1ULL, 0ULL));
  BOOST_CHECK(map(2ULL, 0ULL) == seq_pair(2ULL, 0ULL));
  // new remote binlog file
  start_remote_binlog();
  BOOST_CHECK(map(1ULL, 0ULL) == seq_pair(3ULL, 2ULL));
  BOOST_CHECK(map(2ULL, 0ULL) == seq_pair(4ULL, 2ULL));
  BOOST_CHECK(map(3ULL, 1ULL) == seq_pair(5ULL, 3ULL));
}

BOOST_FIXTURE_TEST_CASE(NonIncreasingRemoteSequenceNumberThrows,
                        translator_fixture) {
  reconnect(0ULL);
  BOOST_CHECK(map(5ULL, 3ULL) == seq_pair(1ULL, 0ULL));
  BOOST_CHECK_THROW(map(5ULL, 4ULL), std::logic_error);
  BOOST_CHECK_THROW(map(2ULL, 1ULL), std::logic_error);
}

BOOST_FIXTURE_TEST_CASE(LocalRotationStartsFromScratch, translator_fixture) {
  reconnect(0ULL);
  BOOST_CHECK(map(10ULL, 8ULL) == seq_pair(1ULL, 0ULL));
  BOOST_CHECK(map(11ULL, 8ULL) == seq_pair(2ULL, 0ULL));
  // new local binlog file in the middle of the remote one
  start_local_binlog();
  BOOST_CHECK(map(12ULL, 10ULL) == seq_pair(1ULL, 0ULL));
  BOOST_CHECK(map(13ULL, 11ULL) == seq_pair(2ULL, 0ULL));
  BOOST_CHECK(map(14ULL, 12ULL) == seq_pair(3ULL, 1ULL));
  // the remote binlog file continues, so its sequence_number must increase
  BOOST_CHECK_THROW(map(14ULL, 13ULL), std::logic_error);
}

BOOST_FIXTURE_TEST_CASE(ReopenedLocalBinlogContinuesNumbering,
                        translator_fixture) {
  // restart of the binlog server, existing local binlog file reopened
  reconnect(last_local_before_reconnection);
  BOOST_CHECK(map(1ULL, 0ULL) == seq_pair(6ULL, 5ULL));
  BOOST_CHECK(map(2ULL, 0ULL) == seq_pair(7ULL, 5ULL));
}

BOOST_FIXTURE_TEST_CASE(DiscardedTransactionIsRenumbered, translator_fixture) {
  reconnect(0ULL);
  BOOST_CHECK(map(1ULL, 0ULL) == seq_pair(1ULL, 0ULL));
  BOOST_CHECK(map(2ULL, 0ULL) == seq_pair(2ULL, 0ULL));
  // connection lost in the middle of the transaction with local
  // sequence_number 2, the storage discarded it
  reconnect(1ULL);
  BOOST_CHECK(map(2ULL, 0ULL) == seq_pair(2ULL, 1ULL));
}

// The scenario from the reconnection to a server with a different commit
// order: we already have Y, the new server has U(10), Y(11), T(12) with T
// depending on U. Y is skipped by the server.
BOOST_FIXTURE_TEST_CASE(GapAfterReconnectionKeepsDependency,
                        translator_fixture) {
  reconnect(last_local_before_reconnection);
  // U
  BOOST_CHECK(map(10ULL, 9ULL) == seq_pair(6ULL, 5ULL));
  // T, must depend on U (local sequence_number 6)
  BOOST_CHECK(map(12ULL, 10ULL) == seq_pair(7ULL, 6ULL));
}

// The new server has U(10), V1(11), V2(12), T(13) with T depending on U,
// while we already have V1 and V2 written after U was skipped by the old
// server.
BOOST_FIXTURE_TEST_CASE(DifferentOrderAfterReconnectionKeepsDependency,
                        translator_fixture) {
  reconnect(last_local_before_reconnection);
  BOOST_CHECK(map(10ULL, 9ULL) == seq_pair(6ULL, 5ULL));
  BOOST_CHECK(map(13ULL, 10ULL) == seq_pair(7ULL, 6ULL));
}

BOOST_FIXTURE_TEST_CASE(LastCommittedInsideGapMapsToPrecedingSegment,
                        translator_fixture) {
  reconnect(0ULL);
  BOOST_CHECK(map(1ULL, 0ULL) == seq_pair(1ULL, 0ULL));
  BOOST_CHECK(map(2ULL, 0ULL) == seq_pair(2ULL, 0ULL));
  // 3 and 4 skipped
  BOOST_CHECK(map(5ULL, 2ULL) == seq_pair(3ULL, 2ULL));
  BOOST_CHECK(map(6ULL, 4ULL) == seq_pair(4ULL, 2ULL));
  BOOST_CHECK(map(7ULL, 5ULL) == seq_pair(5ULL, 3ULL));
}

BOOST_FIXTURE_TEST_CASE(DoubleGap, translator_fixture) {
  // Node 1: T2, T3, T4, T5, T6 can be executed in any order after T1
  // sn  :   1   2   3   4   5   6   7
  // gtid:  T1  T2  T3  T4  T5  T6  T7
  // lc  :   0   1   1   1   1   1   6

  // Node 2: reordered T2, T3, T4, T5, T6 to T4, T2, T5, T3, T6
  // sn  :   1   2   3   4   5   6   7
  // gtid:  T1  T4  T2  T5  T3  T6  T7
  // lc  :   0   1   1   1   1   1   6

  // The scenario:
  // 1. PBS receives T1(1, 0), T2(2, 1), T3(3, 1) from Node 1
  // 2. Node1 goes down
  // 3. PBS reconnects to Node 2 with GTID set T1:T2:T3 and expects to receive
  // T4 ,T5, T6, T7
  // 4. PBS receives T4(2, 1), T5(4, 1), T6(6, 1), T7(7, 6)
  reconnect(0ULL);
  BOOST_CHECK(map(1ULL, 0ULL) == seq_pair(1ULL, 0ULL));
  BOOST_CHECK(map(2ULL, 1ULL) == seq_pair(2ULL, 1ULL));
  BOOST_CHECK(map(3ULL, 1ULL) == seq_pair(3ULL, 1ULL));
  // reconnect to node 2
  reconnect(3ULL);
  BOOST_CHECK(map(2ULL, 1ULL) == seq_pair(4ULL, 3ULL));
  BOOST_CHECK(map(4ULL, 1ULL) == seq_pair(5ULL, 3ULL));
  // only the last segment (T5) is known, so T6 conservatively waits for
  // everything before it (including T5)
  BOOST_CHECK(map(6ULL, 1ULL) == seq_pair(6ULL, 4ULL));
  BOOST_CHECK(map(7ULL, 6ULL) == seq_pair(7ULL, 6ULL));
}

BOOST_FIXTURE_TEST_CASE(InvalidRemoteLastCommittedThrows, translator_fixture) {
  reconnect(0ULL);
  BOOST_CHECK_THROW(map(1ULL, 1ULL), std::logic_error);
}
