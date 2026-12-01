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

#include "binsrv/events/transaction_dependency_translator.hpp"

#include <algorithm>
#include <cassert>
#include <stdexcept>

#include "binsrv/events/common_types.hpp"

#include "util/exception_location_helpers.hpp"

namespace binsrv::events {

void transaction_dependency_translator::continue_from(
    seq_no_t last_local_seq_no) noexcept {
  remote_first_ = 0ULL;
  local_first_ = last_local_seq_no + 1ULL;
  length_ = 0ULL;
}

void transaction_dependency_translator::start_remote_binlog() noexcept {
  remote_first_ = 0ULL;
  local_first_ += length_;
  length_ = 0ULL;
}

void transaction_dependency_translator::start_local_binlog() noexcept {
  // the remote binlog file continues, so the minimum acceptable remote
  // sequence_number is preserved
  remote_first_ += length_;
  local_first_ = 1ULL;
  length_ = 0ULL;
}

[[nodiscard]] transaction_dependency_pair
transaction_dependency_translator::map(
    const transaction_dependency_pair &remote) {
  if (remote.dependency >= remote.seq_no) {
    util::exception_location().raise<std::logic_error>(
        "remote last_committed is greater than or equal to remote "
        "sequence_number");
  }
  if (remote.seq_no < remote_first_ + length_) {
    util::exception_location().raise<std::logic_error>(
        "remote sequence_number does not increase within the remote binlog "
        "file");
  }

  // if the remote last_committed points before the segment (or there is no
  // segment yet), the exact local counterpart is unknown, but it cannot be
  // greater than the local sequence_number of the transaction preceding the
  // segment
  transaction_dependency_pair local{.seq_no = local_first_ + length_,
                                    .dependency = local_first_ - 1ULL};
  if (length_ != 0ULL && remote.dependency >= remote_first_) {
    local.dependency += 1ULL + std::min(remote.dependency - remote_first_,
                                        length_ - seq_no_t{1ULL});
  }
  assert(local.dependency < local.seq_no);

  if (length_ != 0ULL && remote_first_ + length_ == remote.seq_no) {
    ++length_;
  } else {
    remote_first_ = remote.seq_no;
    local_first_ = local.seq_no;
    length_ = 1ULL;
  }

  return local;
}

} // namespace binsrv::events
