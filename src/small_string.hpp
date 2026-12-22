#pragma once

// Small string class with configurable stack-size.

#include <cstddef>
#include <cstdint>

#include <boost/container/small_vector.hpp>

namespace cpp {

template<std::size_t StackLength>
struct small_string {
	void assign(const char* s, std::size_t n)
	{
		if (s == nullptr || n == 0) {
			chars_.clear();
			return;
		}
		chars_.assign(s, s + n);
	}

	void assign(const std::string_view& sv)
	{
		assign(sv.data(), sv.size());
	}

	const char* data() const
	{
		return chars_.data();
	}

	std::size_t size() const
	{
		return chars_.size();
	}

	bool empty() const
	{
		return chars_.empty();
	}

	void clear()
	{
		chars_.clear();
	}

	operator std::string_view() const
	{
		return {data(), size()};
	}

private:
	boost::container::small_vector<char, StackLength> chars_{};
};

} // namespace cpp
