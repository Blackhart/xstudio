// SPDX-License-Identifier: Apache-2.0
/**
 * @file pms/page.hpp
 * @brief One page of find results with an optional continuation cursor.
 */
#pragma once

#include "pms/error.hpp"
#include "pms/value.hpp"

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>

namespace pms {

/**
 * @brief Rows returned by find(), optionally one numbered page.
 *
 * Without a limit, `rows` holds every match and `next_cursor` is absent. With a
 * limit, `next_cursor` is the next page number when this page is full, and
 * absent when the page is short. Pass it to Query::After() to continue. There
 * is no total count in this slice.
 */
struct Page {
    Records rows; ///< Rows in this page, in backend order.
    std::optional<std::string> next_cursor; ///< Next page number, when this page is full.
};

/**
 * @brief Page index carried by a find cursor.
 *
 * An empty cursor is page 1. Any other cursor is the decimal form of an integer
 * greater than zero, with no leading zeros.
 *
 * @param cursor Token from Query::After, or empty for the first page.
 * @return 1-based page number.
 * @throw Error When the cursor is not a page number.
 */
inline std::size_t pageNumber(const std::optional<std::string> &cursor) {
    if (!cursor || cursor->empty()) {
        return 1; ///< The first page has no token.
    }
    try {
        std::size_t consumed = 0;
        const unsigned long long value = std::stoull(*cursor, &consumed, 10);
        if (consumed != cursor->size() || value == 0) {
            throw Error("cursor must be a page number");
        }
        const std::size_t page = static_cast<std::size_t>(value);
        if (std::to_string(page) != *cursor) {
            throw Error("cursor must be a page number"); ///< Rejects a leading zero.
        }
        return page;
    } catch (const Error &) {
        throw;
    } catch (const std::exception &) {
        throw Error("cursor must be a page number");
    }
}

} // namespace pms
