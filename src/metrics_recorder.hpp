#pragma once

// Default scan metrics sink. find_common templates call add_scanned /
// add_match and do not know how counts are stored.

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

	std::uint32_t scanned() const
	{
		return scanned_;
	}

	std::uint32_t matches() const
	{
		return matches_;
	}

private:
	std::uint32_t scanned_ = 0;
	std::uint32_t matches_ = 0;
};

} // namespace cpp
