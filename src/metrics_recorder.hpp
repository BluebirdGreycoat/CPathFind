#pragma once

// Default scan metrics sink. find_common templates call add_scanned /
// add_match / add_skip and do not know how counts are stored.

#include <cstdint>

namespace cpp {

class MetricsRecorder {
public:
	void add_scanned()
	{
		++scanned_;
	}

	void add_match()
	{
		++matches_;
	}

	void add_skip()
	{
		++skipped_;
	}

	std::uint32_t scanned() const
	{
		return scanned_;
	}

	std::uint32_t matches() const
	{
		return matches_;
	}

	std::uint32_t skipped() const
	{
		return skipped_;
	}

private:
	std::uint32_t scanned_ = 0;
	std::uint32_t matches_ = 0;
	std::uint32_t skipped_ = 0;
};

} // namespace cpp
