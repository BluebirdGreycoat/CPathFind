#pragma once

// Match functors for find-nodes scans that are not ContentIDList
// membership. Scan templates live in find_common;
// find_walkable_surfaces passes MatchWalkable.

#include "cid.hpp"
#include "mapblock_extra.hpp"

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

	bool may_contain(const MapBlockExtra* extra) const
	{
		if (!extra || extra->cids.empty()) {
			return true;
		}
		const auto& lib = CidLibrary::instance();
		for (std::uint16_t cid : extra->cids) {
			if ((lib.get(cid) & kCidWalkable) != 0) {
				return true;
			}
		}
		return false;
	}
};

} // namespace match_predicates
} // namespace cpp
