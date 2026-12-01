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

#ifndef BINSRV_EVENTS_TRANSACTION_DEPENDENCY_TRANSLATOR_HPP
#define BINSRV_EVENTS_TRANSACTION_DEPENDENCY_TRANSLATOR_HPP

#include "binsrv/events/transaction_dependency_translator_fwd.hpp" // IWYU pragma: export

#include "binsrv/events/common_types.hpp"

namespace binsrv::events {

// Translates (sequence_number, last_committed) pairs extracted from GTID_LOG /
// ANONYMOUS_GTID_LOG / GTID_TAGGED_LOG events received from a remote server
// into the local logical clock of the binlog file being written in the
// rewrite mode.
//
// The remote logical clock is valid only within a single remote binlog file
// and only for the transactions this remote server has in that file. In the
// stream we receive, some of those transactions may be missing (with GTID
// auto-positioning the server skips the ones we already have, which may
// happen after reconnecting to another server with a different commit order).
// Therefore, instead of preserving the (sequence_number - last_committed)
// distance, which is valid only for gap-free streams, the remote
// last_committed is translated using the last segment of transactions with
// consecutive remote sequence numbers received from the current remote
// binlog file:
// - if it points inside or after the segment, it is translated into the
//   local sequence_number of the last transaction from the segment whose
//   remote sequence_number does not exceed it;
// - if it points before the segment (which may happen only after a gap in
//   the remote sequence numbers), the local sequence_number of the
//   transaction preceding the segment is used (this is always safe but may
//   reduce parallelism);
// - if there is no segment yet, the local sequence_number of the last
//   transaction written before the current remote binlog file started is
//   used.
class transaction_dependency_translator {
public:
  // should be called upon every (re)connection to the remote server,
  // 'last_local_seq_no' is the last sequence_number written to the current
  // local binlog file (may be less than the one assigned by the last 'map()'
  // call if the events of an incomplete transaction were discarded)
  void continue_from(seq_no_t last_local_seq_no) noexcept;

  // should be called at the beginning of every remote binlog file
  void start_remote_binlog() noexcept;

  // should be called when a new local binlog file is started
  void start_local_binlog() noexcept;

  // returns the local counterpart of the 'remote' pair, throws if
  // 'remote.seq_no' does not increase within the current remote binlog file
  [[nodiscard]] transaction_dependency_pair
  map(const transaction_dependency_pair &remote);

  [[nodiscard]] seq_no_t get_last_local_seq_no() const noexcept {
    return local_first_ + length_ - 1ULL;
  }

private:
  // The last segment of transactions with consecutive remote and consecutive
  // local sequence numbers received from the current remote binlog file:
  // remote sequence numbers [remote_first_, remote_first_ + length_) are
  // mapped to local sequence numbers [local_first_, local_first_ + length_).
  // 'length_' equal to 0 means that there is no segment yet, in which case
  // - 'local_first_' is the local sequence_number to be assigned next
  //   (in other words, 'local_first_ + length_' is always the next local
  //   sequence_number);
  // - 'remote_first_' is the minimum acceptable remote sequence_number
  //   (in other words, 'remote_first_ + length_' is always the minimum
  //   acceptable remote sequence_number).
  seq_no_t remote_first_{0ULL};
  seq_no_t local_first_{1ULL};
  seq_no_t length_{0ULL};
};

} // namespace binsrv::events

#endif // BINSRV_EVENTS_TRANSACTION_DEPENDENCY_TRANSLATOR_HPP
