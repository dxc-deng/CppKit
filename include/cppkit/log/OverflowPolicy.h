#pragma once

namespace cppkit::log {

enum class OverflowPolicy {
  k_block,           // wait for queue space; applies backpressure to producers
  k_discard_newest,  // drop the incoming record
  k_discard_oldest,  // drop the oldest queued record to make room
};

}  // namespace cppkit::log
