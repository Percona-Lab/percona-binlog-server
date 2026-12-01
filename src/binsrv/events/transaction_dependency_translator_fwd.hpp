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

#ifndef BINSRV_EVENTS_TRANSACTION_DEPENDENCY_TRANSLATOR_FWD_HPP
#define BINSRV_EVENTS_TRANSACTION_DEPENDENCY_TRANSLATOR_FWD_HPP

#include "binsrv/events/common_types.hpp"

namespace binsrv::events {

// (sequence_number, last_committed) pair from GTID_LOG / ANONYMOUS_GTID_LOG /
// GTID_TAGGED_LOG events
struct transaction_dependency_pair {
  seq_no_t seq_no;
  seq_no_t dependency;

  friend bool operator==(const transaction_dependency_pair &,
                         const transaction_dependency_pair &) = default;
};

class transaction_dependency_translator;

} // namespace binsrv::events

#endif // BINSRV_EVENTS_TRANSACTION_DEPENDENCY_TRANSLATOR_FWD_HPP
