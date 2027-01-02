#pragma once

// ContentIDList stores resolved CIDs compiled from a list of nodename /
// groupname strings. translate_queries expands those strings on the
// worker. match_cid, MatchCid, and copy_wanted_counts read the compiled
// set.

#include "mapblock_extra.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cpp {

// One group: query as given (including "group:") and its member CIDs.
struct GroupQuery {
	std::string key;
	std::vector<std::uint16_t> members;
};

namespace detail {

// Compact CID array. Raise this to keep larger specialized groups on
// the list-walk scan; unique CIDs beyond it promote to the 64k tables.
constexpr std::size_t kCompactWanted = 8;
constexpr std::string_view kGroupPrefix = "group:";

} // namespace detail

// Resolved CIDs compiled from a list of nodename / groupname strings.
// Translate starts compact (specialized groups: lava, chest) and
// promotes to dense 64k flags if unique CIDs exceed kCompactWanted.
// Scan instantiates two loops and picks once; the representations are
// different algorithms, so they cannot share a pointer and do not
// branch per voxel.
struct ContentIDList {
	std::vector<std::uint8_t> flags;
	std::vector<std::uint32_t> counts;
	std::array<std::uint16_t, detail::kCompactWanted> list {};
	std::array<std::uint32_t, detail::kCompactWanted> list_counts {};
	std::size_t list_n = 0;

	bool compact() const
	{
		return flags.empty();
	}
};

// Expand nodename / group: strings to ContentIDList and GroupQuery on
// the worker.
void translate_queries(const std::vector<std::string>& queries,
	ContentIDList& w, std::vector<GroupQuery>& groups);
// Copy non-zero compact list_counts or dense counts into the result map.
void copy_wanted_counts(const ContentIDList& w,
	std::unordered_map<std::uint16_t, std::uint32_t>& out);

// True if translate marked at least one CID (compact list_n, or dense).
inline bool has_cids(const ContentIDList& w)
{
	return !w.compact() || w.list_n > 0;
}

namespace detail {

bool starts_with_group(std::string_view s);
void promote_dense(ContentIDList& w);
void mark_wanted(ContentIDList& w, std::uint16_t cid);
void add_named_query(ContentIDList& w, std::string_view name);
void add_group_query(ContentIDList& w, std::vector<GroupQuery>& groups,
	std::string_view query);

// Compact: linear walk of the CID list. Dense: flags[cid]. Compile-time
// Compact picks one algorithm. Does not increment counts; MatchCid
// tallies after NeighborPredicate so a later under-air reject does not
// count.
//
// i is an out-parameter for the compact path only. On a compact hit it
// writes the index into w.list so MatchCid can ++w.list_counts[*i]
// without walking the list again. Dense membership is flags[cid] and
// does not write *i. i must not be null. Adjacent still calls this for
// membership and ignores i.
template<bool Compact>
bool match_cid(const ContentIDList& w, std::uint16_t cid, std::size_t* i)
{
	if constexpr (Compact) {
		for (std::size_t k = 0; k < w.list_n; ++k) {
			if (w.list[k] == cid) {
				*i = k;
				return true;
			}
		}
		return false;
	} else {
		return w.flags[cid] != 0;
	}
}

// CID-list Match for scan_block. The compact index stays here so the
// scan loop does not need it. operator() is membership; tally runs
// after NeighborPredicate so a later under-air reject does not count.
template<bool Compact>
struct MatchCid {
	ContentIDList& wanted;
	std::size_t i = 0;

	bool operator()(std::uint16_t cid)
	{
		return match_cid<Compact>(wanted, cid, &i);
	}

	void tally(std::uint16_t cid)
	{
		if constexpr (Compact) {
			++wanted.list_counts[i];
		} else {
			++wanted.counts[cid];
		}
	}

	// Null extra or empty cids cannot skip (janitor pending or overflow).
	bool may_contain(const MapBlockExtra* extra) const
	{
		if (!extra || extra->cids.empty()) {
			return true;
		}
		std::size_t wi = 0;
		for (std::uint16_t cid : extra->cids) {
			if (match_cid<Compact>(wanted, cid, &wi)) {
				return true;
			}
		}
		return false;
	}
};

inline bool contains_cid(const ContentIDList& w, std::uint16_t cid)
{
	std::size_t i = 0;
	if (w.compact()) {
		return match_cid<true>(w, cid, &i);
	}
	return match_cid<false>(w, cid, &i);
}

} // namespace detail

inline bool contains_cid(const ContentIDList& w, std::uint16_t cid)
{
	return detail::contains_cid(w, cid);
}

} // namespace cpp
