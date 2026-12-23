#pragma once

// ContentIDList stores resolved CIDs compiled from a list of nodename /
// groupname strings. translate_queries expands those strings on the
// worker. match_cid and copy_wanted_counts read the compiled set.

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

namespace detail {

bool starts_with_group(std::string_view s);
void promote_dense(ContentIDList& w);
void mark_wanted(ContentIDList& w, std::uint16_t cid);
void add_named_query(ContentIDList& w, std::string_view name);
void add_group_query(ContentIDList& w, std::vector<GroupQuery>& groups,
	std::string_view query);

// Compact: linear walk of the CID list. Dense: flags[cid]. Compile-time
// Compact picks one algorithm. Does not increment counts; scan_block
// counts after NeighborPredicate so a later under-air reject does not
// tally.
//
// i is an out-parameter for the compact path only. On a compact hit it
// writes the index into w.list so the caller can ++w.list_counts[*i]
// without walking the list again. Dense membership is flags[cid] and
// does not write *i. i must not be null.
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

} // namespace detail

} // namespace cpp
