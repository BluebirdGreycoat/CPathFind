#pragma once

// Match functors for find-nodes scans that are not ContentIDList
// membership. Scan templates live in find_common;
// find_walkable_surfaces passes MatchWalkable.

#include "cid.hpp"

#include <cstdint>

namespace cpp {
namespace match_predicates {

struct MatchWalkable {
	bool operator()(std::uint16_t cid) const
	{
		return (CidLibrary::instance().get(cid) & kCidWalkable) != 0;
	}

	void tally(std::uint16_t) const
	{
	}
};

} // namespace match_predicates
} // namespace cpp
