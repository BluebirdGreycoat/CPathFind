// Compile nodename / groupname strings into a ContentIDList
// (worker-thread, no lua_*).

#include "content_id_list.hpp"
#include "cid.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cpp {

namespace detail {

bool starts_with_group(std::string_view s)
{
	return s.size() >= kGroupPrefix.size()
		&& s.substr(0, kGroupPrefix.size()) == kGroupPrefix;
}

void promote_dense(ContentIDList& w)
{
	w.flags.assign(kCidCount, 0);
	w.counts.assign(kCidCount, 0);
	for (std::size_t i = 0; i < w.list_n; ++i) {
		w.flags[w.list[i]] = 1;
	}
	w.list_n = 0;
}

void mark_wanted(ContentIDList& w, std::uint16_t cid)
{
	if (!w.compact()) {
		w.flags[cid] = 1;
		return;
	}
	for (std::size_t i = 0; i < w.list_n; ++i) {
		if (w.list[i] == cid) {
			return;
		}
	}
	if (w.list_n >= kCompactWanted) {
		promote_dense(w);
		w.flags[cid] = 1;
		return;
	}
	w.list[w.list_n] = cid;
	w.list_counts[w.list_n] = 0;
	++w.list_n;
}

void add_named_query(ContentIDList& w, std::string_view name)
{
	const auto cid = CidLibrary::instance().cid_of(name);
	if (!cid) {
		return;
	}
	mark_wanted(w, *cid);
}

void add_group_query(ContentIDList& w, std::vector<GroupQuery>& groups,
	std::string_view query)
{
	for (const GroupQuery& g : groups) {
		if (g.key == query) {
			return;
		}
	}
	GroupQuery g;
	g.key = query;
	const std::string_view group = query.substr(kGroupPrefix.size());
	CidLibrary& lib = CidLibrary::instance();
	// Worker-thread translation: expand this group to member CIDs once.
	// Unused slots have empty names and are skipped. The voxel scan never
	// calls in_group.
	for (std::uint32_t cid = 0; cid < kCidCount; ++cid) {
		const auto c = static_cast<std::uint16_t>(cid);
		if (lib.name(c).empty()) {
			continue;
		}
		if (!lib.in_group(c, group)) {
			continue;
		}
		mark_wanted(w, c);
		g.members.push_back(c);
	}
	groups.push_back(std::move(g));
}

} // namespace detail

void translate_queries(const std::vector<std::string>& queries,
	ContentIDList& w, std::vector<GroupQuery>& groups)
{
	for (const std::string& q : queries) {
		if (detail::starts_with_group(q)) {
			detail::add_group_query(w, groups, q);
		} else {
			detail::add_named_query(w, q);
		}
	}
}

void copy_wanted_counts(const ContentIDList& w,
	std::unordered_map<std::uint16_t, std::uint32_t>& out)
{
	if (w.compact()) {
		for (std::size_t i = 0; i < w.list_n; ++i) {
			const std::uint32_t n = w.list_counts[i];
			if (n != 0) {
				out[w.list[i]] = n;
			}
		}
		return;
	}
	for (std::size_t cid = 0; cid < kCidCount; ++cid) {
		if (!w.flags[cid]) {
			continue;
		}
		const std::uint32_t n = w.counts[cid];
		if (n != 0) {
			out[static_cast<std::uint16_t>(cid)] = n;
		}
	}
}

} // namespace cpp
