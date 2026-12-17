// Copyright (c) 2023-2024 Percona and/or its affiliates.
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

#include "binsrv/storage_core.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iterator>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "binsrv/basic_keyring.hpp"
#include "binsrv/basic_logger.hpp"
#include "binsrv/basic_storage_backend.hpp"
#include "binsrv/binlog_file_metadata.hpp"
#include "binsrv/encryption_format_type.hpp"
#include "binsrv/keyring_factory.hpp"
#include "binsrv/keyring_record.hpp"
#include "binsrv/log_severity.hpp"
#include "binsrv/main_config.hpp"
#include "binsrv/replication_config.hpp"
#include "binsrv/replication_mode_type.hpp"
#include "binsrv/rewrite_config.hpp"
#include "binsrv/storage_backend_factory.hpp"
#include "binsrv/storage_config.hpp"
#include "binsrv/storage_metadata.hpp"

#include "binsrv/events/common_types.hpp"
#include "binsrv/events/composite_binlog_name.hpp"
#include "binsrv/events/protocol_traits_fwd.hpp"

#include "binsrv/gtids/gtid_set.hpp"

#include "binsrv/models/binlog_file_encryption_record.hpp"

#include "opensslpp/cipher_context.hpp"
#include "opensslpp/crypto_rng.hpp"

#include "util/byte_range.hpp"
#include "util/byte_span.hpp"
#include "util/ctime_timestamp_range.hpp"
#include "util/dynamic_byte_buffer_fwd.hpp"
#include "util/exception_location_helpers.hpp"

namespace binsrv {

[[nodiscard]] models::binlog_file_encryption_record
binlog_encryption_record::to_model(const binlog_encryption_record &record) {
  models::binlog_file_encryption_record model{};

  auto &file_key_envelope{model.get<"file_key_envelope">()};
  file_key_envelope.get<"kek_id">() = record.kek_id;
  file_key_envelope.get<"data_hex">() = record.file_key_encrypted_with_kek;
  if (record.iv_for_file_key_encryption.has_value()) {
    file_key_envelope.get<"iv_hex">() = *record.iv_for_file_key_encryption;
  }
  if (record.tag_of_file_key_encryption.has_value()) {
    file_key_envelope.get<"tag_hex">() = *record.tag_of_file_key_encryption;
  }

  auto &file_data_envelope{model.get<"file_data_envelope">()};
  file_data_envelope.get<"cipher">() = record.data_cipher;
  file_data_envelope.get<"iv_hex">() = record.iv_for_data_encryption;
  if (record.tag_of_data_encryption.has_value()) {
    file_data_envelope.get<"tag_hex">() = *record.tag_of_data_encryption;
  }
  return model;
}

[[nodiscard]] binlog_encryption_record binlog_encryption_record::from_model(
    const models::binlog_file_encryption_record &model) {
  binlog_encryption_record record{};

  const auto &file_key_envelope{model.get<"file_key_envelope">()};
  record.kek_id = file_key_envelope.get<"kek_id">();
  const auto file_key_raw{file_key_envelope.get<"data_hex">().get_data()};
  record.file_key_encrypted_with_kek.assign(std::cbegin(file_key_raw),
                                            std::cend(file_key_raw));
  if (file_key_envelope.get<"iv_hex">().has_value()) {
    const auto file_key_iv_raw{file_key_envelope.get<"iv_hex">()->get_data()};
    record.iv_for_file_key_encryption.emplace(std::cbegin(file_key_iv_raw),
                                              std::cend(file_key_iv_raw));
  }
  if (file_key_envelope.get<"tag_hex">().has_value()) {
    const auto file_key_tag_raw{file_key_envelope.get<"tag_hex">()->get_data()};
    record.tag_of_file_key_encryption.emplace(std::cbegin(file_key_tag_raw),
                                              std::cend(file_key_tag_raw));
  }

  const auto &file_data_envelope{model.get<"file_data_envelope">()};
  record.data_cipher = file_data_envelope.get<"cipher">();
  const auto file_data_iv_raw{file_data_envelope.get<"iv_hex">().get_data()};
  record.iv_for_data_encryption.assign(std::cbegin(file_data_iv_raw),
                                       std::cend(file_data_iv_raw));
  if (file_data_envelope.get<"tag_hex">().has_value()) {
    const auto file_data_tag_raw{
        file_data_envelope.get<"tag_hex">()->get_data()};
    record.tag_of_data_encryption.emplace(std::cbegin(file_data_tag_raw),
                                          std::cend(file_data_tag_raw));
  }
  return record;
}

storage_core::storage_core(basic_logger_ptr logger, const main_config &config,
                           storage_construction_mode_type construction_mode)
    : logger_{std::move(logger)}, construction_mode_{construction_mode},
      backend_{} {
  assert(logger_);

  const auto &replication_config{config.root().get<"replication">()};
  // we need a copy of replication mode as replication_mode_ will be
  // overwritten by load_metadata() later
  const auto replication_mode{replication_config.get<"mode">()};
  replication_mode_ = replication_mode;

  const auto &storage_config{config.root().get<"storage">()};

  const auto &keyring_config{config.root().get<"keyring">()};
  if (keyring_config.has_value()) {
    keyring_ = keyring_factory::create(keyring_config->get<"uri">());
  }
  const auto &encryption_config{storage_config.get<"encryption">()};
  initialize_storage_encryption(encryption_config);

  backend_ = storage_backend_factory::create(storage_config);

  auto storage_objects{backend_->list_objects()};
  remove_temporary_objects(storage_objects);

  if (storage_objects.empty()) {
    // initialized on a new / empty storage - just save metadata and return
    if (construction_mode_ == storage_construction_mode_type::streaming) {
      save_metadata();
    }
    return;
  }

  const auto metadata_it{std::as_const(storage_objects).find(metadata_name)};
  if (metadata_it == std::cend(storage_objects)) {
    util::exception_location().raise<std::logic_error>(
        "storage is not empty but does not contain metadata");
  }
  storage_objects.erase(metadata_it);

  // as load_metadata() will be updating 'encryption_format_', saving it here
  // to use for validation later
  const auto encryption_format{encryption_format_};
  load_metadata();
  validate_metadata(replication_mode, encryption_format);
  // in case when storage metadata file is present and did not have encryption
  // format specified, but it is set in the configuration file, we need to
  // update storage metadata; the querying_only mode never modifies the
  // storage, so in that mode the format recorded in the metadata is kept
  if (construction_mode_ != storage_construction_mode_type::querying_only &&
      !encryption_format_.has_value() && encryption_format.has_value()) {
    encryption_format_ = encryption_format;
    save_metadata();
  }

  // if after metadata erasure 'storage_objects' is empty, then this means
  // that it has only metadata in it that passes validation and we can
  // consider it as an initialized empty storage, so just return
  if (storage_objects.empty()) {
    return;
  }

  // objects left after improper shutdown are collected here and removed
  // only after the whole storage has been validated, so that nothing is
  // removed from a storage that cannot be repaired automatically
  storage_object_name_list garbage_object_names;

  const auto binlog_index_it{storage_objects.find(default_binlog_index_name)};
  if (binlog_index_it == std::cend(storage_objects)) {
    // as binlog index file is created after the very first binlog data file
    // and its metadata file are created, the concurrent query-only operation
    // may intrude exactly between these two steps, so for query-only operations
    // we should not consider the absence of binlog index file as an error;
    // the querying_only mode never modifies the storage, so it must return
    // here without even attempting to detect (and log) leftover objects
    if (construction_mode == storage_construction_mode_type::querying_only) {
      return;
    }
    if (collect_interrupted_first_binlog_objects(storage_objects,
                                                 garbage_object_names)) {
      remove_garbage_objects(garbage_object_names);
      return;
    }
    util::exception_location().raise<std::logic_error>(
        "storage is not empty but does not contain binlog index");
  }
  storage_objects.erase(binlog_index_it);

  // extracting all binlog file metadata files into a separate container
  storage_object_name_container storage_metadata_objects;
  for (auto storage_object_it{std::cbegin(storage_objects)};
       storage_object_it != std::cend(storage_objects);) {
    const std::filesystem::path object_name{storage_object_it->first};
    if (object_name.has_extension() &&
        object_name.extension() == binlog_metadata_extension) {
      auto object_node = storage_objects.extract(storage_object_it++);
      storage_metadata_objects.insert(std::move(object_node));
    } else {
      ++storage_object_it;
    }
  }
  load_binlog_index();
  collect_interrupted_rotation_objects(
      storage_objects, storage_metadata_objects, garbage_object_names);
  collect_interrupted_purge_objects(storage_objects, storage_metadata_objects,
                                    garbage_object_names);
  validate_binlog_index(storage_objects);

  load_and_validate_binlog_metadata_set(storage_objects,
                                        storage_metadata_objects);
  assert(binlog_records_.empty() ||
         !binlog_records_.front().previous_gtids.has_value() ||
         purged_gtids_ == binlog_records_.front().previous_gtids);
  validate_rewrite_base_file_name(replication_config.get<"rewrite">());

  remove_garbage_objects(garbage_object_names);
}

storage_core::~storage_core() = default;

void storage_core::set_purged_gtids(const gtids::gtid_set &purged_gtids) {
  if (!is_in_gtid_replication_mode()) {
    util::exception_location().raise<std::logic_error>(
        "cannot set purged GTIDs in position-based replication mode");
  }

  const std::unique_lock lock{mutex_};
  if (!is_empty_unsafe()) {
    util::exception_location().raise<std::logic_error>(
        "cannot set purged GTIDs in a non-empty storage");
  }
  purged_gtids_ = purged_gtids;
}

[[nodiscard]] std::string storage_core::get_backend_description() const {
  // no mutex protection needed as this method calls a const
  // method on an instance of basic_storage_backend that reads only data
  // that was set only once during construction
  return backend_->get_description();
}

[[nodiscard]] bool storage_core::is_in_gtid_replication_mode() const noexcept {
  // no need to acquire the mutex as replication_mode_ is immutable after
  // construction
  return replication_mode_ == replication_mode_type::gtid;
}

[[nodiscard]] bool storage_core::is_binlog_open() const {
  const std::shared_lock lock{mutex_};
  return backend_->is_stream_open();
}

[[nodiscard]] open_binlog_status
storage_core::open_binlog(const events::composite_binlog_name &binlog_name) {
  ensure_streaming_mode();

  const std::unique_lock lock{mutex_};

  auto result{open_binlog_status::opened_with_data_present};

  // here we either create a new binlog file if its name is not presentin the
  // "binlog_records_", or we open an existing one and append to it, in which
  // case we need to make sure that the current position is properly set
  const bool binlog_exists{
      std::ranges::find(std::as_const(binlog_records_), binlog_name,
                        &binlog_record::name) != std::cend(binlog_records_)};

  // in the case when binlog exists, the name must be equal to the last item in
  // "binlog_records_" list and "position_" must be set to a non-zero value
  if (binlog_exists) {
    if (binlog_name != get_current_binlog_name_unsafe()) {
      util::exception_location().raise<std::logic_error>(
          "cannot open an existing binlog that is not the latest one for "
          "append");
    }
    if (get_flushed_position_unsafe() == 0ULL) {
      util::exception_location().raise<std::logic_error>(
          "invalid position set when opening an existing binlog");
    }
  }

  const auto mode{binlog_exists ? storage_backend_open_stream_mode::append
                                : storage_backend_open_stream_mode::create};
  const auto open_stream_offset{backend_->open_stream(binlog_name.str(), mode)};

  if (binlog_exists) {
    result = open_existing_binlog_file_internal(open_stream_offset);
  } else {
    result = open_new_binlog_file_internal(binlog_name);
  }

  return result;
}

void storage_core::write_event_block(
    util::const_byte_span event_block_data, const gtids::gtid_set &block_gtids,
    const util::ctime_timestamp_range &block_timestamps,
    events::seq_no_t block_max_sequence_number) {
  ensure_streaming_mode();

  const std::unique_lock lock{mutex_};

  write_data_to_stream(event_block_data,
                       get_current_binlog_record_unsafe().encryption,
                       get_current_binlog_record_unsafe().size);
  get_current_binlog_record_unsafe().size += std::size(event_block_data);
  if (is_in_gtid_replication_mode()) {
    auto &optional_added_gtids{get_current_binlog_record_unsafe().added_gtids};
    if (optional_added_gtids.has_value()) {
      *optional_added_gtids += block_gtids;
    }
  }
  get_current_binlog_record_unsafe().timestamps.add_range(block_timestamps);
  get_current_binlog_record_unsafe().last_sequence_number =
      block_max_sequence_number;

  save_binlog_metadata(get_current_binlog_record_unsafe());
}

void storage_core::close_binlog() {
  ensure_streaming_mode();

  const std::unique_lock lock{mutex_};

  backend_->close_stream();
}

[[nodiscard]] std::pair<binlog_record_container, std::string>
storage_core::purge_binlogs(const events::composite_binlog_name &target) {
  ensure_purging_mode();

  const std::unique_lock lock{mutex_};
  if (is_empty_unsafe()) {
    util::exception_location().raise<std::runtime_error>(
        "cannot purge: binlog storage is empty");
  }
  const auto &front_base_name{binlog_records_.front().name.get_base_name()};
  if (target.get_base_name() != front_base_name) {
    util::exception_location().raise<std::runtime_error>(
        "cannot purge: target binlog name has a different base name than "
        "the binlog records in the storage");
  }
  const auto target_it{std::ranges::find(std::as_const(binlog_records_), target,
                                         &binlog_record::name)};
  if (target_it == std::cend(binlog_records_)) {
    util::exception_location().raise<std::runtime_error>(
        "cannot purge: target binlog name is not present in the storage");
  }
  // refuse to purge the current tail: emptying the storage would lose
  // the resume position (current binlog name / position in position
  // mode, executed GTID set in GTID mode) and force the next 'fetch' /
  // 'pull' to re-stream from the very beginning of the source's
  // retained binlog history.
  if (target_it == std::prev(std::cend(binlog_records_))) {
    util::exception_location().raise<std::runtime_error>(
        "cannot purge: target is the current tail binlog file; at least "
        "one binlog file must remain in the storage to preserve the "
        "resume position");
  }

  // step 1: extract the prefix [begin, target_it + 1) - this
  // becomes the set of records we are going to drop on disk; the
  // returned vector preserves the original order so the caller can
  // use it directly to produce a response
  const auto victim_count{static_cast<std::size_t>(
      std::distance(std::cbegin(binlog_records_), target_it) + 1)};
  binlog_record_container removed_records;
  removed_records.reserve(victim_count);
  std::move(std::begin(binlog_records_),
            std::begin(binlog_records_) +
                static_cast<std::ptrdiff_t>(victim_count),
            std::back_inserter(removed_records));
  binlog_records_.erase(std::begin(binlog_records_),
                        std::begin(binlog_records_) +
                            static_cast<std::ptrdiff_t>(victim_count));

  // step 2: rewrite the binlog index from the surviving records left
  // in 'binlog_records_' after step 1 (always non-empty thanks to the
  // tail-refusal guard above). 'save_binlog_index' goes through the
  // backend's atomic-overwrite 'put_object', so from this point on
  // the purge is considered committed - any subsequent failure
  // leaves leftover payload / metadata files no longer referenced by
  // the index, which 'collect_interrupted_purge_objects()' picks up as
  // garbage on next startup.
  save_binlog_index();

  // step 3: best-effort removal of the victim payload + metadata
  // objects; any failure here is intentionally swallowed - the index
  // has already been committed and reporting a "file could not be
  // removed" error to the caller would falsely suggest that the
  // purge itself failed; the resulting leftovers will be removed as
  // garbage on next startup.
  // We materialise the (metadata + payload) names for every victim
  // into a single batch and hand it to 'basic_storage_backend::
  // remove_objects', which runs the backend's durability barrier
  // exactly once at the end of the batch - so the whole batch
  // amortises to a single fsync(2) on the local filesystem backend
  // (and a no-op on S3) instead of O(N) syncs.
  std::vector<std::string> victim_object_names;
  victim_object_names.reserve(std::size(removed_records) * 2U);
  for (const auto &victim : removed_records) {
    victim_object_names.emplace_back(
        generate_binlog_metadata_name(victim.name));
    victim_object_names.emplace_back(victim.name.str());
  }
  std::string cleanup_warning_message;
  try {
    backend_->remove_objects(victim_object_names);
  } catch (const std::exception &e) {
    // 'remove_objects' re-raises the first per-name failure (if any)
    // after running the durability barrier; we do not propagate it
    // to the caller because the index has already been committed
    // and any leftover payload/metadata files will be removed as
    // garbage on the next startup. We just
    // capture the underlying message so the caller can surface it
    // under a 'warning' status in the JSON response.
    cleanup_warning_message = e.what();
  }

  return {std::move(removed_records), std::move(cleanup_warning_message)};
}

[[nodiscard]] events::composite_binlog_name storage_core::get_next_binlog_name(
    const events::composite_binlog_name &current) const {
  const std::shared_lock lock{mutex_};
  if (current.is_empty()) {
    return is_empty_unsafe() ? events::composite_binlog_name{}
                             : binlog_records_.front().name;
  }

  const auto current_it{std::ranges::find(std::as_const(binlog_records_),
                                          current, &binlog_record::name)};
  if (current_it == std::cend(binlog_records_)) {
    util::exception_location().raise<std::runtime_error>(
        "binlog name is not present in the storage");
  }

  const auto next_it{std::next(current_it)};
  return next_it == std::cend(binlog_records_) ? events::composite_binlog_name{}
                                               : next_it->name;
}

[[nodiscard]] bool storage_core::contains_binlog(
    const events::composite_binlog_name &binlog_name) const {
  const std::shared_lock lock{mutex_};
  return std::ranges::find(std::as_const(binlog_records_), binlog_name,
                           &binlog_record::name) != std::cend(binlog_records_);
}

[[nodiscard]] events::composite_binlog_name
storage_core::get_auto_positioning_binlog_name(
    const gtids::gtid_set &gtids) const {
  if (!is_in_gtid_replication_mode()) {
    util::exception_location().raise<std::logic_error>(
        "cannot auto-position binlog name in position-based replication mode");
  }

  const std::shared_lock lock{mutex_};
  if (is_empty_unsafe()) {
    return {};
  }

  // here we are looking for the first binlog file that contains at least
  // one transaction that is not included in the 'gtids'

  // in the case when the 'gtids' is empty, we should look for the first
  // binlog file that has at least one transaction (not just
  // FORMAT_DESCRIPTION, PREVIOUS_GTIDS, and ROTATE / STOP)

  // in both cases, the '!(*optional_added_gtids - gtids).is_empty()'
  // condition works as expected

  for (const auto &record : binlog_records_) {
    const auto &optional_added_gtids{record.added_gtids};
    if (!optional_added_gtids.has_value()) {
      util::exception_location().raise<std::logic_error>(
          "binlog record does not have added GTIDs in GTID-enabled storage");
    }
    if (!(*optional_added_gtids - gtids).is_empty()) {
      return record.name;
    }
  }
  // if previous "for" did not return, it means that everything that storage
  // has is included in 'gtids' - in this case we return the last binlog name
  // (the active one, which may still be updated with new transactions)
  return binlog_records_.back().name;
}

[[nodiscard]] storage_fetch_result_type storage_core::fetch_event_block(
    const events::composite_binlog_name &binlog_name,
    const util::byte_range &range, util::dynamic_byte_buffer &buffer) const {
  if (binlog_name.is_empty()) {
    util::exception_location().raise<std::runtime_error>(
        "cannot fetch event block from an empty binlog name");
  }

  if (!range.has_length()) {
    util::exception_location().raise<std::runtime_error>(
        "cannot fetch event block with an open range");
  }

  if (range.get_offset() < events::magic_binlog_offset) {
    util::exception_location().raise<std::runtime_error>(
        "cannot fetch event block from an offset less than the magic binlog "
        "offset");
  }

  const std::shared_lock lock{mutex_};

  // making sure binlog name exists in the storage
  const auto record_it{std::ranges::find(std::as_const(binlog_records_),
                                         binlog_name, &binlog_record::name)};
  if (record_it == std::cend(binlog_records_)) {
    util::exception_location().raise<std::runtime_error>(
        "cannot fetch event block from a non-existent binlog name");
  }

  // making sure that the specified 'range' has an offset that is not beyond
  // the end of the specified binlog
  const auto read_offset{range.get_offset()};
  if (read_offset > record_it->size) {
    util::exception_location().raise<std::runtime_error>(
        "cannot fetch event block from a position beyond the end of the "
        "binlog");
  }

  // early return if we request a read from the end of the binlog file
  if (read_offset == record_it->size) {
    // we go this path even when the length of the range is zero
    buffer.clear();
    // the result depends on whether this is the active binlog file or not
    return std::next(record_it) == std::cend(binlog_records_)
               ? storage_fetch_result_type::active_file_eof
               : storage_fetch_result_type::non_active_file_eof;
  }

  // an early return if the requested range is empty
  // (and requested offset is within the valid range of the binlog)
  if (range.is_empty()) {
    buffer.clear();
    return storage_fetch_result_type::success_full;
  }

  const std::uint64_t read_length{
      std::min(range.get_length(), record_it->size - read_offset)};
  const util::byte_range resolved_range{read_offset, read_length};

  auto result_buffer{backend_->get_object(binlog_name.str(), resolved_range)};

  // If the binlog file is encrypted, decrypt the fetched ciphertext block
  // in place.
  if (record_it->encryption.has_value()) {
    const auto &encryption_record{*record_it->encryption};
    const auto file_key_decrypted{decrypt_file_key(encryption_record)};

    auto data_decryption_context{opensslpp::cipher_context::create_with_offset(
        read_offset, opensslpp::cipher_context_operation_type::decryption,
        encryption_record.data_cipher, file_key_decrypted,
        encryption_record.iv_for_data_encryption)};

    const util::byte_span result_buffer_v{result_buffer};
    data_decryption_context.update(result_buffer_v, result_buffer_v);
    data_decryption_context.finalize();
  }

  buffer = std::move(result_buffer);
  return read_length == range.get_length()
             ? storage_fetch_result_type::success_full
             : storage_fetch_result_type::success_truncated;
}

[[nodiscard]] std::string storage_core::get_binlog_uri(
    const events::composite_binlog_name &binlog_name) const {
  // no mutex protection needed as this method calls a const
  // method on an instance of basic_storage_backend that reads only data
  // that was set only once during construction
  return backend_->get_object_uri(binlog_name.str());
}

[[nodiscard]] std::string storage_core::get_keyring_description() const {
  // no mutex protection needed as this method calls a const
  // method on an immutable keyring instance
  return is_keyring_initialized() ? keyring_->get_description()
                                  : "keyring is not initialized";
}

[[nodiscard]] std::string storage_core::get_active_kek_description() const {
  // no mutex protection needed as this method calls a chain of const
  // methods on an immutable keyring instance
  return has_active_kek() ? keyring_->get_key(active_kek_id_).get_description()
                          : "active KEK is not set";
}

[[nodiscard]] std::string
storage_core::get_encryption_format_description() const {
  // no mutex protection needed as this method reads data
  // set only once during construction
  return encryption_format_.has_value()
             ? std::string{to_string_view(*encryption_format_)}
             : std::string{"encryption format is not set"};
}

void storage_core::remove_temporary_objects(
    storage_object_name_container &object_names) {
  using remove_object_container = std::vector<std::string>;
  remove_object_container remove_objects;
  for (auto it{std::begin(object_names)}; it != std::end(object_names);) {
    const std::filesystem::path object_name{it->first};
    if (object_name.has_extension() &&
        object_name.extension() == tmp_storage_object_suffix) {
      auto object_node = object_names.extract(it++);
      remove_objects.emplace_back(std::move(object_node.key()));
      logger_->log_format(log_severity::warning,
                          "found temporary storage object '{}' left after "
                          "improper shutdown",
                          object_name.string());
    } else {
      ++it;
    }
  }
  if (remove_objects.empty()) {
    return;
  }

  // for querying-only mode we do not perform any modifying operations - just
  // clear the 'object_names' container and return
  if (construction_mode_ == storage_construction_mode_type::querying_only) {
    return;
  }

  backend_->remove_objects(remove_objects);
  logger_->log_format(log_severity::warning,
                      "removed {} temporary storage object(s) left after "
                      "improper shutdown",
                      remove_objects.size());
}

[[nodiscard]] bool storage_core::is_empty_binlog_metadata(
    const events::composite_binlog_name &binlog_name) const {
  // the binlog metadata file of a newly created binlog file records only the
  // magic binlog payload size and it is not updated before the binlog index
  // is (binlog metadata files are always written atomically, so a crash
  // cannot leave a partially written one)
  try {
    return load_binlog_metadata(binlog_name).size ==
           events::magic_binlog_offset;
  } catch (const std::exception &) {
    return false;
  }
}

[[nodiscard]] bool storage_core::collect_interrupted_first_binlog_objects(
    storage_object_name_container &object_names,
    storage_object_name_list &garbage_object_names) const {
  // PBS does the following when it creates the very first binlog file in
  // the storage:
  // 1. Creates a new binlog data file
  // 2. Creates a new binlog metadata file
  // 3. Creates the binlog index with the new binlog data file entry

  // Here we try to deal with the following scenarios:
  // 1. If crash happens after (1), we will have only 1 binlog data file and
  //    no binlog index.
  // 2. If crash happens after (2), we will have 1 binlog data file, its
  //    binlog metadata file and no binlog index.
  // 3. If the removal of the objects from scenario (2) fails in the middle
  //    (the removal does not stop at the first failure), we may also have
  //    only 1 binlog metadata file and no binlog index.
  // In all these scenarios the binlog file holds no events, as events are
  // written only after the binlog index is created: its data file holds the
  // magic binlog payload at most (less if the crash happened before it was
  // fully written) and its metadata file records the magic binlog payload
  // size.
  // Anything else without the binlog index means that the binlog index was
  // lost or that the storage contains objects not created by the Binlog
  // Server - the storage cannot be repaired automatically in this case.

  if (std::size(object_names) > 2U) {
    return false;
  }
  // the binlog file name can be taken from any of the remaining objects, as
  // it is either the binlog data file name or the binlog metadata file name
  std::filesystem::path binlog_path{std::cbegin(object_names)->first};
  if (binlog_path.extension() == binlog_metadata_extension) {
    binlog_path = binlog_path.stem();
  }
  events::composite_binlog_name binlog_name;
  try {
    binlog_name = events::composite_binlog_name::parse(binlog_path.string());
  } catch (const std::exception &) {
    return false;
  }
  auto data_object_name{binlog_name.str()};
  auto metadata_object_name{generate_binlog_metadata_name(binlog_name)};
  const auto data_object_it{object_names.find(data_object_name)};
  const bool has_data_object{data_object_it != std::end(object_names)};
  const bool has_metadata_object{object_names.contains(metadata_object_name)};
  if (std::size(object_names) !=
      (has_data_object ? 1UZ : 0UZ) + (has_metadata_object ? 1UZ : 0UZ)) {
    return false;
  }
  if ((has_data_object &&
       data_object_it->second > events::magic_binlog_offset) ||
      (has_metadata_object && !is_empty_binlog_metadata(binlog_name))) {
    return false;
  }

  // binlog metadata file goes first to the removal list (if the removal
  // fails in the middle, we will end up in scenario (1) or (3) described
  // above)
  if (has_metadata_object) {
    logger_->log_format(log_severity::warning,
                        "found binlog metadata file '{}' left after an "
                        "interrupted creation of the first binlog file",
                        metadata_object_name);
    garbage_object_names.push_back(std::move(metadata_object_name));
  }
  if (has_data_object) {
    logger_->log_format(log_severity::warning,
                        "found binlog data file '{}' left after an "
                        "interrupted creation of the first binlog file",
                        data_object_name);
    garbage_object_names.push_back(std::move(data_object_name));
  }
  object_names.clear();
  return true;
}

void storage_core::collect_interrupted_rotation_objects(
    storage_object_name_container &object_names,
    storage_object_name_container &object_metadata_names,
    storage_object_name_list &garbage_object_names) const {
  // TODO: This automatic recovery procedure won't cover the case when the
  //       crash happens during the binlog rotation with base name change
  //       (e.g. 'binlog.000001' -> 'my_base.000001'). In this case, manual
  //       user intervention will be required.

  // PBS does the following on binlog rotation:
  // 1. Creates a new binlog data file
  // 2. Creates a new binlog metadata file
  // 3. Updates the binlog index to include the new binlog data file entry

  // Here we try to deal with the following scenarios:
  // 1. If crash happens after (1), we will have only 1 orphaned binlog data
  //    file - the one that follows the last binlog file from the binlog
  //    index.
  // 2. If crash happens after (2), we will have this orphaned binlog data
  //    file and its orphaned binlog metadata file.
  // 3. If the removal of the objects from scenario (2) fails in the middle
  //    (the removal does not stop at the first failure), we may also have
  //    only the orphaned binlog metadata file.
  // In all these scenarios the orphaned binlog file holds no events, as
  // events are written only after the binlog index is updated: its data file
  // holds the magic binlog payload at most (less if the crash happened before
  // it was fully written) and its metadata file records the magic binlog
  // payload size. Anything else means that the binlog index lost its last
  // entry and the storage cannot be repaired automatically.

  if (binlog_records_.empty()) {
    return;
  }

  events::composite_binlog_name next_binlog_name;
  try {
    next_binlog_name = binlog_records_.back().name.next();
  } catch (const std::exception &) {
    // the last binlog file has the largest possible sequence number, so
    // there cannot be a binlog file that follows it
    return;
  }

  auto next_binlog_name_str{next_binlog_name.str()};
  const auto object_it{object_names.find(next_binlog_name_str)};
  auto next_binlog_metadata_name_str{
      generate_binlog_metadata_name(next_binlog_name)};
  const auto metadata_it{
      object_metadata_names.find(next_binlog_metadata_name_str)};
  const bool has_data_object{object_it != std::end(object_names)};
  const bool has_metadata_object{metadata_it !=
                                 std::end(object_metadata_names)};
  if (!has_data_object && !has_metadata_object) {
    return;
  }
  if ((has_data_object && object_it->second > events::magic_binlog_offset) ||
      (has_metadata_object && !is_empty_binlog_metadata(next_binlog_name))) {
    return;
  }

  // binlog metadata file goes first to the removal list (if the removal
  // fails in the middle, we will end up in scenario (1) or (3) described
  // above)
  if (has_metadata_object) {
    object_metadata_names.erase(metadata_it);
    logger_->log_format(log_severity::warning,
                        "found binlog metadata file '{}' left after an "
                        "interrupted binlog rotation",
                        next_binlog_metadata_name_str);
    garbage_object_names.push_back(std::move(next_binlog_metadata_name_str));
  }
  if (has_data_object) {
    object_names.erase(object_it);
    logger_->log_format(log_severity::warning,
                        "found binlog data file '{}' left after an "
                        "interrupted binlog rotation",
                        next_binlog_name_str);
    garbage_object_names.push_back(std::move(next_binlog_name_str));
  }
}

void storage_core::collect_interrupted_purge_objects(
    storage_object_name_container &object_names,
    storage_object_name_container &object_metadata_names,
    storage_object_name_list &garbage_object_names) const {
  // PBS does the following on binlog purge:
  // 1. Updates the binlog index to exclude the purged binlog file entries
  //    (purged binlog files always precede the remaining ones in the binlog
  //    index and have the same base name as the first remaining one)
  // 2. Removes the binlog metadata file and the binlog data file of each
  //    purged binlog file

  // Here we try to deal with the following scenario:
  // 1. If crash happens after (1) or in the middle of (2), we will have
  //    orphaned binlog metadata / data files of the purged binlog files -
  //    files that have the same base name as the first binlog file from the
  //    binlog index and a smaller sequence number.

  if (binlog_records_.empty()) {
    return;
  }

  const auto &first_binlog_name{binlog_records_.front().name};
  const auto is_purged_binlog_name{
      [&first_binlog_name](std::string_view binlog_name) {
        try {
          const auto parsed_binlog_name{
              events::composite_binlog_name::parse(binlog_name)};
          return parsed_binlog_name.get_base_name() ==
                     first_binlog_name.get_base_name() &&
                 parsed_binlog_name.get_sequence_number() <
                     first_binlog_name.get_sequence_number();
        } catch (const std::exception &) {
          return false;
        }
      }};

  // binlog metadata files go first to the removal list (in the same order
  // as in purge step (2))
  for (auto it{std::begin(object_metadata_names)};
       it != std::end(object_metadata_names);) {
    const auto binlog_name{std::filesystem::path{it->first}.stem().string()};
    if (!is_purged_binlog_name(binlog_name)) {
      ++it;
      continue;
    }
    logger_->log_format(log_severity::warning,
                        "found binlog metadata file '{}' left after an "
                        "interrupted binlog purge",
                        it->first);
    garbage_object_names.push_back(it->first);
    it = object_metadata_names.erase(it);
  }
  for (auto it{std::begin(object_names)}; it != std::end(object_names);) {
    if (!is_purged_binlog_name(it->first)) {
      ++it;
      continue;
    }
    logger_->log_format(log_severity::warning,
                        "found binlog data file '{}' left after an "
                        "interrupted binlog purge",
                        it->first);
    garbage_object_names.push_back(it->first);
    it = object_names.erase(it);
  }
}

void storage_core::remove_garbage_objects(
    const storage_object_name_list &garbage_object_names) {
  if (garbage_object_names.empty()) {
    return;
  }

  // in the querying_only mode the storage is never modified
  if (construction_mode_ == storage_construction_mode_type::querying_only) {
    return;
  }

  backend_->remove_objects(garbage_object_names);
  logger_->log_format(
      log_severity::warning,
      "removed {} storage object(s) left after improper shutdown",
      std::size(garbage_object_names));
}

void storage_core::initialize_storage_encryption(
    const optional_encryption_config &encryption_config) {
  if (encryption_config.has_value()) {
    encryption_format_ = encryption_config->get<"format">();
    if (!is_keyring_initialized()) {
      util::exception_location().raise<std::logic_error>(
          "encryption is enabled but keyring is not initialized");
    }
    const auto &kek_id{encryption_config->get<"kek_id">()};
    if (!keyring_->contains(kek_id)) {
      util::exception_location().raise<std::runtime_error>(
          "keyring does not contain the specified KEK ID");
    }
    active_kek_id_ = kek_id;
    active_data_cipher_ = encryption_config->get<"cipher">();

    // make sure that random file keys (of length that corresponds to the
    // active data cipher) can be encrypted with the active KEK -
    // for instance, if active data cipher is AES-192-CRT (key length 24
    // bytes), then the active KEK cannot be of ECB or CBC mode as these
    // ciphers can only encrypt data of length that is a multiple of the
    // block size (16 bytes)
    const auto &keyring_record{keyring_->get_key(active_kek_id_)};
    if (opensslpp::cipher_context::get_key_size_in_bytes(active_data_cipher_) %
            opensslpp::cipher_context::get_block_size_in_bytes(
                keyring_record.get<"cipher">()) !=
        0U) {
      util::exception_location().raise<std::runtime_error>(
          "active data cipher key length is not compatible with the active "
          "KEK cipher block size");
    }
  }
}

void storage_core::ensure_streaming_mode() const {
  if (construction_mode_ != storage_construction_mode_type::streaming) {
    util::exception_location().raise<std::logic_error>(
        "operation requires storage to be constructed in streaming mode");
  }
}

void storage_core::ensure_purging_mode() const {
  if (construction_mode_ != storage_construction_mode_type::purging) {
    util::exception_location().raise<std::logic_error>(
        "operation requires storage to be constructed in purging mode");
  }
}

[[nodiscard]] open_binlog_status storage_core::open_new_binlog_file_internal(
    const events::composite_binlog_name &binlog_name) {

  auto encryption_record{generate_binlog_encryption_record()};
  // writing the magic binlog footprint only if this is a newly
  // created file
  write_data_to_stream(events::magic_binlog_payload, encryption_record, 0ULL);

  gtids::optional_gtid_set previous_binlog_gtids{};
  gtids::optional_gtid_set added_binlog_gtids{};
  if (is_in_gtid_replication_mode()) {
    previous_binlog_gtids = get_gtids_unsafe();
    added_binlog_gtids = gtids::gtid_set{};
  }

  binlog_records_.emplace_back(
      binlog_name, events::magic_binlog_offset,
      std::move(previous_binlog_gtids), std::move(added_binlog_gtids),
      util::ctime_timestamp_range{}, events::seq_no_t{},
      std::move(encryption_record));
  save_binlog_metadata(get_current_binlog_record_unsafe());
  save_binlog_index();
  return open_binlog_status::created;
}
[[nodiscard]] open_binlog_status
storage_core::open_existing_binlog_file_internal(
    std::uint64_t open_stream_offset) {
  assert(get_flushed_position_unsafe() == open_stream_offset);
  if (open_stream_offset >= events::magic_binlog_offset) {
    return open_stream_offset == events::magic_binlog_offset
               ? open_binlog_status::opened_at_magic_payload_offset
               : open_binlog_status::opened_with_data_present;
  }
  assert(open_stream_offset == 0ULL);

  write_data_to_stream(events::magic_binlog_payload,
                       get_current_binlog_record_unsafe().encryption, 0ULL);
  get_current_binlog_record_unsafe().size = events::magic_binlog_offset;
  return open_binlog_status::opened_empty;
}

void storage_core::load_binlog_index() {
  const auto index_content_buffer{
      backend_->get_object(default_binlog_index_name)};
  std::string index_content{util::as_string_view(index_content_buffer)};
  // TODO: switch to std::ispanstream when clang has it implemented
  // opening in text mode
  std::istringstream index_iss{std::move(index_content)};
  std::string current_line;
  while (std::getline(index_iss, current_line)) {
    if (current_line.empty()) {
      continue;
    }
    const std::filesystem::path current_binlog_path{current_line};
    if (current_binlog_path.parent_path() != default_binlog_index_entry_path) {
      util::exception_location().raise<std::logic_error>(
          "binlog index contains an entry that has an invalid path");
    }
    auto current_binlog_name{current_binlog_path.filename().string()};

    if (current_binlog_name == default_binlog_index_name) {
      util::exception_location().raise<std::logic_error>(
          "binlog index contains a reference to the binlog index name");
    }
    const auto current_binlog_name_parsed{
        events::composite_binlog_name::parse(current_binlog_name)};
    if (std::ranges::find(std::as_const(binlog_records_),
                          current_binlog_name_parsed,
                          &binlog_record::name) != std::cend(binlog_records_)) {
      util::exception_location().raise<std::logic_error>(
          "binlog index contains a duplicate entry");
    }
    gtids::optional_gtid_set previous_binlog_gtids{};
    gtids::optional_gtid_set added_binlog_gtids{};
    if (is_in_gtid_replication_mode()) {
      previous_binlog_gtids = gtids::gtid_set{};
      added_binlog_gtids = gtids::gtid_set{};
    }
    binlog_records_.emplace_back(
        current_binlog_name_parsed, 0ULL, std::move(previous_binlog_gtids),
        std::move(added_binlog_gtids), util::ctime_timestamp_range{});
  }
}

void storage_core::validate_binlog_index(
    const storage_object_name_container &object_names) const {
  // in the querying_only mode we allow discrepancies between the binlog index
  // and the actual objects in the storage
  if (construction_mode_ == storage_construction_mode_type::querying_only) {
    return;
  }

  for (auto const &record : binlog_records_) {
    if (!object_names.contains(record.name.str())) {
      util::exception_location().raise<std::logic_error>(
          "binlog index contains a reference to a non-existing object");
    }
  }

  if (std::size(object_names) != std::size(binlog_records_)) {
    util::exception_location().raise<std::logic_error>(
        "storage contains an object that is not "
        "referenced in the binlog index");
  }

  // TODO: add integrity checks (parsing + checksumming) for the binlog
  //       files in the index
}

void storage_core::save_binlog_index() const {
  std::ostringstream oss;
  for (const auto &record : binlog_records_) {
    std::filesystem::path binlog_path{default_binlog_index_entry_path};
    binlog_path /= record.name.str();
    oss << binlog_path.generic_string() << '\n';
  }
  const auto content{oss.str()};
  backend_->put_object(default_binlog_index_name,
                       util::as_const_byte_span(content));
}

void storage_core::load_metadata() {
  const auto metadata_content{backend_->get_object(metadata_name)};
  const storage_metadata metadata{util::as_string_view(metadata_content)};
  replication_mode_ = metadata.root().get<"mode">();
  encryption_format_ = metadata.root().get<"encryption">();
}

void storage_core::validate_metadata(
    replication_mode_type replication_mode,
    const optional_encryption_format_type &encryption_format) const {
  if (replication_mode != replication_mode_) {
    util::exception_location().raise<std::logic_error>(
        "replication mode provided to initialize storage differs from the one "
        "stored in metadata");
  }

  if (encryption_format_.has_value() && encryption_format.has_value() &&
      *encryption_format_ != *encryption_format) {
    // if both encryption formats (the existing one loaded from the storage
    // metadata file and a new one specified in the configuration file) are
    // present and have different values, then this is an error
    util::exception_location().raise<std::logic_error>(
        "storage encryption format provided to initialize storage differs from "
        "the one stored in metadata");
  }
}

void storage_core::validate_rewrite_base_file_name(
    const optional_rewrite_config &rewrite_config) const {
  if (!rewrite_config.has_value() || binlog_records_.empty()) {
    return;
  }
  // in 'rewrite' mode new binlog file names are derived from the name of the
  // last binlog file in a non-empty storage, so the base file name from the
  // configuration must match it
  const auto &configured_base_file_name{
      rewrite_config->get<"base_file_name">()};
  const auto &storage_base_file_name{
      binlog_records_.back().name.get_base_name()};
  if (configured_base_file_name != storage_base_file_name) {
    util::exception_location().raise<std::logic_error>(
        "rewrite base file name '" + configured_base_file_name +
        "' provided to initialize storage differs from the base name '" +
        storage_base_file_name + "' of binlog files in the storage");
  }
}

void storage_core::save_metadata() const {
  storage_metadata metadata{};
  metadata.root().get<"mode">() = replication_mode_;
  metadata.root().get<"encryption">() = encryption_format_;
  const auto content{metadata.str()};
  backend_->put_object(metadata_name, util::as_const_byte_span(content));
}

[[nodiscard]] std::string storage_core::generate_binlog_metadata_name(
    const events::composite_binlog_name &binlog_name) {
  std::string binlog_metadata_name{binlog_name.str()};
  binlog_metadata_name += storage_core::binlog_metadata_extension;
  return binlog_metadata_name;
}

[[nodiscard]] binlog_record storage_core::load_binlog_metadata(
    const events::composite_binlog_name &binlog_name) const {
  const auto content{
      backend_->get_object(generate_binlog_metadata_name(binlog_name))};
  binlog_file_metadata metadata{util::as_string_view(content)};

  const auto &optional_encryption_metadata{metadata.root().get<"encryption">()};
  return binlog_record{
      .name = binlog_name,
      .size = metadata.root().get<"size">(),
      .previous_gtids = metadata.root().get<"previous_gtids">(),
      .added_gtids = metadata.root().get<"added_gtids">(),
      .timestamps = {metadata.root().get<"min_timestamp">(),
                     metadata.root().get<"max_timestamp">()},
      .last_sequence_number = metadata.root().get<"last_sequence_number">(),
      .encryption = optional_encryption_metadata.has_value()
                        ? binlog_encryption_record::from_model(
                              *optional_encryption_metadata)
                        : optional_binlog_encryption_record{}};
}

void storage_core::validate_binlog_metadata(const binlog_record &record) const {
  if (is_in_gtid_replication_mode()) {
    if (!record.previous_gtids.has_value()) {
      util::exception_location().raise<std::logic_error>(
          "missing previous GTID set in the binlog metadata while in GTID "
          "replication "
          "mode");
    }
    if (!record.added_gtids.has_value()) {
      util::exception_location().raise<std::logic_error>(
          "missing added GTID set in the binlog metadata while in GTID "
          "replication "
          "mode");
    }
  } else {
    if (record.previous_gtids.has_value()) {
      util::exception_location().raise<std::logic_error>(
          "found previous GTID set in the binlog metadata while in position "
          "replication mode");
    }
    if (record.added_gtids.has_value()) {
      util::exception_location().raise<std::logic_error>(
          "found added GTID set in the binlog metadata while in position "
          "replication mode");
    }
  }
}

void storage_core::validate_binlog_encryption_record(
    const binlog_record &record) const {
  // make sure that if the encryption record is present in the binlog
  // metadata, keyring must be initialized and contain the KEK with the
  // ID specified in the encryption record
  if (record.encryption.has_value()) {
    if (!is_keyring_initialized()) {
      util::exception_location().raise<std::logic_error>(
          "found encryption record in the binlog metadata but keyring is not "
          "initialized");
    }
    if (!keyring_->contains(record.encryption->kek_id)) {
      util::exception_location().raise<std::logic_error>(
          "found encryption record in the binlog metadata but keyring does not "
          "contain the specified KEK ID");
    }
  }
}

void storage_core::save_binlog_metadata(const binlog_record &record) const {
  binlog_file_metadata metadata{};
  metadata.root().get<"size">() = record.size;
  metadata.root().get<"previous_gtids">() = record.previous_gtids;
  metadata.root().get<"added_gtids">() = record.added_gtids;
  metadata.root().get<"min_timestamp">() =
      util::ctime_timestamp{record.timestamps.get_min_timestamp()};
  metadata.root().get<"max_timestamp">() =
      util::ctime_timestamp{record.timestamps.get_max_timestamp()};
  metadata.root().get<"last_sequence_number">() = record.last_sequence_number;
  const auto &record_encryption{record.encryption};
  if (record_encryption.has_value()) {
    metadata.root().get<"encryption">() =
        binlog_encryption_record::to_model(*record_encryption);
  }
  const auto content{metadata.str()};
  backend_->put_object(generate_binlog_metadata_name(record.name),
                       util::as_const_byte_span(content));
}

void storage_core::recover_binlog_file_size(const binlog_record &record,
                                            std::uint64_t actual_size,
                                            bool is_last) {
  // validating that the size stored in the metadata matches the actual size
  if (record.size == actual_size) {
    return;
  }
  // in case when Binlog Server process was not properly shut down
  // there is a chance that there will be mismatch between the actual
  // binlog data file size and the 'size' field in the binlog metadata

  // if this mismatch was found in the most recent binlog file, we can
  // perform automatic recovery (truncating binlog data file content to
  // the size from the metadata)
  if (!is_last) {
    util::exception_location().raise<std::logic_error>(
        "size from the binlog metadata does not match the actual binlog "
        "size");
  }
  // performing recovery
  if (record.size > actual_size) {
    util::exception_location().raise<std::logic_error>(
        "cannot perform recovery - size from the binlog metadata is "
        "bigger than the actual binlog file size");
  }
  const auto binlog_file_name{record.name.str()};
  backend_->resize_object(binlog_file_name, record.size);
  logger_->log_format(log_severity::warning,
                      "recovered binlog file '{}' by truncating it to "
                      "the size from the metadata",
                      binlog_file_name);
}

void storage_core::load_and_validate_binlog_metadata_set(
    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
    const storage_object_name_container &object_names,
    const storage_object_name_container &object_metadata_names) {
  auto record_it{std::begin(binlog_records_)};
  while (record_it != std::end(binlog_records_)) {
    binlog_record loaded_binlog_metadata{};
    try {
      const auto binlog_metadata_name{
          generate_binlog_metadata_name(record_it->name)};
      if (!object_metadata_names.contains(binlog_metadata_name)) {
        util::exception_location().raise<std::logic_error>(
            "missing metadata for a binlog listed in the binlog index");
      }
      loaded_binlog_metadata = load_binlog_metadata(record_it->name);
      validate_binlog_metadata(loaded_binlog_metadata);
    } catch (const std::exception &) {
      if (construction_mode_ == storage_construction_mode_type::querying_only) {
        // in the querying_only mode we just skip invalid metadata and the
        // corresponding binlog file - this allows to query an otherwise
        // unusable storage and retrieve information about valid binlog files
        // from it, which can be useful for debugging / forensics purposes
        record_it = binlog_records_.erase(record_it);
        continue;
      }
      throw;
    }
    // keyring problems are configuration errors, not storage damage, so they
    // must not be skipped even in the querying_only mode
    validate_binlog_encryption_record(loaded_binlog_metadata);
    // validating binlog size from the metadata only makes sense if we are not
    // in the querying_only mode
    if (construction_mode_ != storage_construction_mode_type::querying_only) {
      const auto actual_binlog_file_size{
          object_names.at(record_it->name.str())};
      const bool is_last{std::next(record_it) == std::end(binlog_records_)};
      recover_binlog_file_size(loaded_binlog_metadata, actual_binlog_file_size,
                               is_last);
    }
    *record_it = std::move(loaded_binlog_metadata);
    ++record_it;
  }
  // after this loop position_ and gtids_ should store the values from the last
  // binlog file metadata

  if (construction_mode_ != storage_construction_mode_type::querying_only) {
    if (std::size(object_metadata_names) != std::size(binlog_records_)) {
      util::exception_location().raise<std::logic_error>(
          "found metadata for a non-existing binlog");
    }
  }

  // if we are in GTID replication mode, then we can consider previous GTIDs
  // from the first binlog metadata as purged GTIDs for the whole storage
  if (!binlog_records_.empty()) {
    const auto &optional_previous_gtids{binlog_records_.front().previous_gtids};
    if (optional_previous_gtids.has_value()) {
      purged_gtids_ = *optional_previous_gtids;
    }
  }
}

[[nodiscard]] optional_binlog_encryption_record
storage_core::generate_binlog_encryption_record() const {
  if (!has_active_kek()) {
    return std::nullopt;
  }

  // we identify the KEK record in the keyring by the active KEK ID,
  // specified in the main configuration file
  // ('<storage.encryption.kek_id>' parameter)
  const auto &keyring_record{keyring_->get_key(active_kek_id_)};

  // identifying the cipher name and the key data from the
  // keyring record - this data will be used to encrypt random file
  // keys generated for new binlog data files
  const auto &kek_cipher{keyring_record.get<"cipher">()};
  const auto &kek{keyring_record.get<"data_hex">().get_data()};

  // identify the size of the IV that will be used for file key
  // encryption based on the KEK cipher; if the KEK cipher is in ECB mode, then
  // the IV is not used and its size will be 0
  const auto iv_size_for_file_key_encryption{
      opensslpp::cipher_context::get_iv_size_in_bytes(kek_cipher)};
  util::optional_hex_value_storage iv_for_file_key_encryption{};
  util::const_byte_span iv_for_file_key_encryption_v{};
  if (iv_size_for_file_key_encryption != 0U) {
    // generating random IV for file key encryption
    iv_for_file_key_encryption.emplace(iv_size_for_file_key_encryption);
    opensslpp::crypto_rng::generate(*iv_for_file_key_encryption);
    iv_for_file_key_encryption_v = *iv_for_file_key_encryption;
  }

  // identify the size of the file key based on the active data cipher
  const auto file_key_size{
      opensslpp::cipher_context::get_key_size_in_bytes(active_data_cipher_)};

  // generating random file key
  util::hex_value_storage file_key{file_key_size};
  opensslpp::crypto_rng::generate(file_key);

  // creating an encryption context with the KEK cipher, the KEK, and
  // the IV for file key encryption
  opensslpp::cipher_context file_key_encryption_context{
      opensslpp::cipher_context_operation_type::encryption, kek_cipher, kek,
      iv_for_file_key_encryption_v};

  // identify the size of the file key encryption tag from the encryption
  // (should be non-zero only for GCM modes)
  const auto file_key_encryption_tag_size{
      file_key_encryption_context.get_tag_size_in_bytes()};
  // provisioning the optional storage for the file key encryption tag
  util::optional_hex_value_storage tag_of_file_key_encryption{};
  util::byte_span tag_of_file_key_encryption_v{};
  if (file_key_encryption_tag_size != 0U) {
    tag_of_file_key_encryption.emplace(file_key_encryption_tag_size);
    tag_of_file_key_encryption_v = *tag_of_file_key_encryption;
  }

  // performing the file key encryption and finalizing the tag (if any)
  util::hex_value_storage file_key_encrypted_with_kek{file_key_size};
  file_key_encryption_context.update(file_key, file_key_encrypted_with_kek);
  file_key_encryption_context.finalize(tag_of_file_key_encryption_v);

  // identifying the size of the IV that will be used for data encryption based
  // on the active data cipher
  const auto iv_length_for_data_encryption{
      opensslpp::cipher_context::get_iv_size_in_bytes(active_data_cipher_)};
  // generating random IV for file data encryption
  util::hex_value_storage iv_for_data_encryption{iv_length_for_data_encryption};
  opensslpp::crypto_rng::generate(iv_for_data_encryption);

  // the tag of data encryption will be generated during the actual data
  // encryption
  binlog_encryption_record encryption_record{
      .kek_id = active_kek_id_,
      .file_key_encrypted_with_kek = file_key_encrypted_with_kek,
      .iv_for_file_key_encryption = iv_for_file_key_encryption,
      .tag_of_file_key_encryption = tag_of_file_key_encryption,
      .data_cipher = active_data_cipher_,
      .iv_for_data_encryption = iv_for_data_encryption,
      .tag_of_data_encryption = {}};

  return encryption_record;
}

util::hex_value_storage storage_core::decrypt_file_key(
    const binlog_encryption_record &encryption_record) const {
  // as for security reasons our intent is to not store file keys in plaintext
  // permanently, we need to decrypt the file key with the KEK before we can
  // use it for data encryption / decryption.

  const auto &keyring_record{keyring_->get_key(encryption_record.kek_id)};

  const auto &kek_cipher{keyring_record.get<"cipher">()};
  const auto &kek{keyring_record.get<"data_hex">().get_data()};

  util::const_byte_span iv_for_file_key_encryption_v{};
  if (encryption_record.iv_for_file_key_encryption.has_value()) {
    iv_for_file_key_encryption_v =
        *encryption_record.iv_for_file_key_encryption;
  };
  util::const_byte_span tag_of_file_key_encryption_v{};
  if (encryption_record.tag_of_file_key_encryption.has_value()) {
    tag_of_file_key_encryption_v =
        *encryption_record.tag_of_file_key_encryption;
  }

  opensslpp::cipher_context file_key_decryption_context{
      opensslpp::cipher_context_operation_type::decryption, kek_cipher, kek,
      iv_for_file_key_encryption_v, tag_of_file_key_encryption_v};
  util::hex_value_storage file_key_decrypted{
      std::size(encryption_record.file_key_encrypted_with_kek)};
  file_key_decryption_context.update(
      encryption_record.file_key_encrypted_with_kek, file_key_decrypted);
  file_key_decryption_context.finalize();

  return file_key_decrypted;
}

void storage_core::write_data_to_stream(
    util::const_byte_span data,
    const optional_binlog_encryption_record &encryption_record,
    std::uint64_t offset) {
  if (!encryption_record.has_value()) {
    // an early return when no encryption is needed
    backend_->write_data_to_stream(data);
    return;
  }

  const auto file_key_decrypted{decrypt_file_key(*encryption_record)};

  // creating an context for data encryption with the data cipher, the file
  // key (decrypted previously), and the IV for data encryption

  auto data_encryption_context{opensslpp::cipher_context::create_with_offset(
      offset, opensslpp::cipher_context_operation_type::encryption,
      encryption_record->data_cipher, file_key_decrypted,
      encryption_record->iv_for_data_encryption)};

  util::optional_hex_value_storage tag_of_data_encryption{};
  util::byte_span tag_of_data_encryption_v{};
  const auto data_encryption_tag_size{
      data_encryption_context.get_tag_size_in_bytes()};
  if (data_encryption_tag_size != 0U) {
    tag_of_data_encryption.emplace(data_encryption_tag_size);
    tag_of_data_encryption_v = *tag_of_data_encryption;
  }

  util::hex_value_storage encrypted_data{std::size(data)};
  data_encryption_context.update(data, encrypted_data);
  data_encryption_context.finalize(tag_of_data_encryption_v);

  backend_->write_data_to_stream(encrypted_data);

  // TODO: update file data encryption tag here, if one day we decide to
  //       support GCM mode for file data encryption
}

} // namespace binsrv
