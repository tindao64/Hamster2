//
// Created by tin on 2026-12-01.
//


#pragma once
#include "types.hpp"
#include "misc/error.hpp"

namespace Hamster {

    class BackingStore {
    public:

        static constexpr Index SWAP_LOC_POISON = 0x1FFFFF;
        static constexpr Index SWAP_LOC_AUTO = 0x1FFFFE;

        virtual ~BackingStore() = default;

        /**
         * Swap out a page. Must not block.
         * Automatically marks a location as used.
         *
         * @param target_location The desired location to swap to. May be ignored. value 0x1FFFFE for
         *  auto-allocate some free location in the swap device
         * @param page_data The page data to swap out
         * @return The location the page was actually swapped to. Will be retrieved later from here
         * @retval EAGAIN Swap operation in progress. Call again with same args to check status
         */
        virtual Expect<Index> swap_out(Index target_location, const void *page_data) = 0;

        /**
         * Swap in a page. Must not block.
         *
         * @param source_location The space to swap in from
         * @param page_data The page to write into
         * @retval EAGAIN Swap operation in progress. Call again with same args to check status
         */
        virtual Expect<> swap_in(Index source_location, void *page_data) = 0;


        /**
         * Mark a location as unused and ready for overwriting with a different page.
         * This may do nothing if the device doesn't do allocation
         *
         * @param location the location to mark
         * @retval EAGAIN operation in progress. call again with same args to check status
         */
        virtual Expect<> mark_unused(Index location) = 0;
    };
}

