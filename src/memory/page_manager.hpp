//
// Created by tin on 2026-11-23.
//

#pragma once

#include <assert.h>
#include <cstring>
#include <debug/debug.h>

#include "constants.hpp"
#include "misc/error.hpp"
#include "misc/permissions.hpp"

namespace Hamster {
    class PageDataDescriptor {
    public:
        static const PageDataDescriptor INVALID;

        // Special permissions:
        // write+execute: INVALID

        constexpr void set_perms(const Permissions p) {
            this->perms = p;
        }

        constexpr Permissions get_perms() const {
            return this->perms;
        }

        constexpr friend bool operator==(PageDataDescriptor, PageDataDescriptor) = default;

    private:

        friend class PageManager;

        constexpr PageDataDescriptor(const uint32_t page_data_id, const Permissions perms = Permissions::READ | Permissions::WRITE,
            const bool is_cow = true, const uint8_t swapper_id = 1)
            : page_data_id(page_data_id), perms(perms), is_cow(is_cow), swapper_id(swapper_id) {
        }

        uint32_t page_data_id : 24;
        uint32_t perms : 3;
        uint32_t is_cow : 1;

        // 0 == none, 1 == default, 2+ == other
        uint32_t swapper_id : 4;
    };

    // that thing should be cheap always
    static_assert(std::is_trivially_copy_assignable_v<PageDataDescriptor>);
    static_assert(std::is_trivially_copy_constructible_v<PageDataDescriptor>);
    static_assert(std::is_trivially_move_assignable_v<PageDataDescriptor>);
    static_assert(std::is_trivially_move_constructible_v<PageDataDescriptor>);
    static_assert(std::is_trivially_destructible_v<PageDataDescriptor>);


    constexpr PageDataDescriptor PageDataDescriptor::INVALID{
        0, Permissions::WRITE | Permissions::EXECUTE, false, 0
    };

    template<>
    inline constexpr const PageDataDescriptor &error_val<PageDataDescriptor> = PageDataDescriptor::INVALID;

    class PageManager {
        /*
         * abstracts a 64GB flat memory space that is swapped in and out on demand
         */


        union PageDataSlot {
            uint8_t data[PAGE_SIZE];
            uint16_t next_free;
        };

        struct PageDataMetadataPage {
            union Entry {
                // This is used only when the page is currently in memory, and
                // not swapped out
                struct {
                    uint32_t refcount : 10;
                    // whether the page is completely swapped out
                    // May be 0 when the page has a swap
                    // operation in progress
                    uint32_t is_swapped : 1; // = 0

                    // the lower 16 bits go in the swap_location_lower16_table
                    // when the page is in ram, so we can put the data slot
                    // index here
                    uint32_t swap_location_upper5 : 5;

                    // The index of the physical data slot
                    // special state: 0xFFFF zero page
                    uint32_t data_slot_index : 16;
                } paged_in;

                // this is when the page is swapped out
                struct {
                    uint32_t refcount : 10;
                    uint32_t is_swapped : 1; // = 1

                    // special state: 0x1FFFFF explicitly invalid
                    // special state: 0x1FFFFE unspecified swap location
                    uint32_t swap_location : 21;
                } swapped_out;

                // When the page in question is not used yet
                struct {
                    uint32_t next_free : 24;
                } unallocated;
            };

            Entry entries[1024];
        };

        using PageMetadata = PageDataMetadataPage::Entry;

    public:




        PageManager(void *page_block, Size page_block_size, void *metadata_block, Size metadata_size);



        /**
         * Read from the page without blocking
         *
         * Undefined if page_data_id is not valid
         * Undefined if page_offset < 0 or page_offset + size > PAGE_SIZE
         *
         * @param page The page to read from
         * @param page_offset The offset within the page
         * @param buf The buffer to read into
         * @param size The number of bytes to read
         * @retval EAGAIN Would need to block and swap in the page
         * @retval EACCES page does not have read permission
         * @retval EFAULT page has been invalidated
         */
        Expect<> try_read(PageDataDescriptor page, Offset page_offset, void *buf, Size size);

        /**
         * Write to a page without blocking
         *
         * This may modify `page`, if it hits a CoW operation and the underlying
         * page data needs to change.
         *
         * Undefined if page_data_id is invalid
         * Undefined if page_offset < 0 or page_offset + size > PAGE_SIZE
         *
         * @param page The page to write to
         * @param page_offset where to write
         * @param buf the data to write
         * @param size how many bytes to write
         * @retval EAGAIN would need to swap in the page
         * @retval EACCES Page is unwritable
         * @retval EFAULT Page is explicitly invalidated
         */
        Expect<> try_write(PageDataDescriptor &page, Offset page_offset, const void *buf, Size size);


        /**
         * Create a new zeroed out page, without blocking
         *
         * @param perms The permissions of the new handle
         * @param is_shared Whether the page should be a shared page, or an anonymous page
         * @param swapper_id The swap location to use. 1 for default, 0 for none, 2+ for custom
         * @return The new page
         * @retval EAGAIN Would need to swap something out to make space
         * @retval ENOMEM Nothing left to allocate
         */
        Expect<PageDataDescriptor> try_alloc_page(Permissions perms = Permissions::RW, bool is_shared = false,
            uint8_t swapper_id = 1);

        /**
         * Copies a page, either sharing it or marking it as CoW, without blocking
         *
         * @param page The page to copy
         * @return The new page
         * @retval EAGAIN Would need to swap in the page, or swap something out to make space
         * @retval EACCES Page does not have read permissions
         * @retval ENOMEM Page refcount is full, and page is a shared page (not CoW)
         * @retval EFAULT Page is explicitly invalidated
         */
        Expect<PageDataDescriptor> try_copy_page(PageDataDescriptor page);

        /**
         * Free a page, without blocking
         *
         * @param page The page to free
         * @retval EAGAIN Would need to swap in the page metadata
         */
        Expect<> try_free_page(PageDataDescriptor &page);

    private:
        uint16_t num_slots; // power of 2

        // A pointer to the first free page data ID in the forward
        // linked list, formed by PageDataMetadataPage::Entry::next_free
        uint32_t first_free_page_data_id;

        // SLOW memory

        // Indexed by physical page slot
        PageDataSlot *page_slots; // size [num_slots]

        // A pointer to the first free page slot in the free
        // slot forward linked list
        // 0xFFFF for none
        uint16_t first_free_page_slot;

        // The number of available page slots
        uint16_t num_free_slots;

        // FAST memory

        // the LOWER 16 BITS of the swap locations, only for
        // the actively paged in pages
        // This lets us squeeze the data slot into the
        // page metadata page, so you get O(1) indirection from
        // a paged in page to its data slot without scanning
        //
        // Indexed by physical page slot
        uint16_t *swap_location_lower16_table; // size [num_slots]

        // the CLOCK bit queue
        // We put this in a separate bit block instead of squeezing
        // sparsely into some other table, for faster CLOCK
        // scanning, so you can compare 32 bits at once instead of one
        //
        // Indexed by `clock_bitset[physical_page_slot >> 5] <<
        //      physical_page_slot & 0x1F`
        uint32_t *clock_bitset; // size [num_slots / 32]
        uint16_t clock_hand;

        // A separate bitset of pinned pages
        // Also separated on its own, since the CLOCK routine needs
        // to efficiently scan for unpinned pages
        //
        // Indexed by `pinned_bitset[physical_page_slot >> 5] <<
        //      physical_page_slot & 0x1F`
        uint32_t *pinned_bitset; // size [num_slots / 32]

        // These bitsets are indexed the same way

        // whether the page has been changed in memory since
        // swapping in
        uint32_t *dirty_bitset; // size [num_slots / 32]

        // if a swap operation is in progress
        uint32_t *swap_busy_bitset; // size [num_slots / 32]

        // these 16 pages are the metadata of the metadata pages
        // prevents circular dependency, where swapping in a
        // metadata page needs to swap in its parent metadata page
        PageDataMetadataPage *root_metadata_pages; // size [16]

        // Reverse mapping table, Page Slot -> Page Data ID
        // Accessed as (page_slot_data_id_upper[physical_page_slot] << 16
        //      | page_slot_data_id_lower[physical_page_slot])`
        uint8_t *page_slot_data_id_upper; // size [num_slots]
        uint16_t *page_slot_data_id_lower; // size [num_slots]

        // Swapper IDs for the currently paged in pages
        // In each one, LSBits come before MSBits (i.e. stored as 21 43 65)
        // Accessed as [physical_page_slot >> 1] & 0xF and [physical_page_slot >> 1] >> 4
        uint8_t *swapper_ids; // size [num_slots / 2]





        static bool bitset_get(const uint32_t *bitset, uint16_t index);
        static void bitset_set(uint32_t *bitset, uint16_t index, bool val);

        uint32_t page_slot_data_id_get(uint16_t page_slot_id) const;
        void page_slot_data_id_set(uint16_t page_slot_id, uint32_t page_data_id);

        uint8_t swapper_id_get(uint16_t page_slot_id) const;
        void swapper_id_set(uint16_t page_slot_id, uint8_t swapper_id);

        // If page is not in memory:
        // - Allocate a raw page slot
        // - swap in
        //
        // Attempts to swap in if page is not in memory already
        // Takes both a page descriptor and page metadata, so that we know both,
        // the page ID/swap settings and the page metadata
        // without calling try_get_page_metadata a bunch
        // The metadata must be pinned!
        Expect<> try_ensure_paged_in(PageDataDescriptor page, PageMetadata *metadata);

        // calls try_ensure_paged_in
        Expect<uint8_t *> try_get_page_data(PageDataDescriptor page, Permissions required_perms, PageMetadata *metadata);

        // deep copies if refcount > 1, does nothing if refcount == 1 or if page is not CoW
        // Also allocates real page for zero pages
        // If this indeed splits, then it will unpin the
        // metadata and reassign the new (pinned) one
        Expect<> try_cow_split_if_needed(PageDataDescriptor &page, PageMetadata *&metadata);

        // Check if there are page slots available
        // If yes:
        // - Pop first one off linked list
        // If no:
        // - wait until one appears
        // Raw operations on the data blocks
        Expect<uint16_t> try_alloc_raw_page_slot();
        void free_raw_page_slot(uint16_t page_data_slot_id);


        // Pins the metadata page in, PLEASE UNPIN!!!
        // will not allocate a new metadata page for nonexistent ID
        Expect<PageMetadata *> try_get_page_metadata(PageDataDescriptor page);

        // Unpins the page metadata obtained above
        void unpin_page_metadata(PageDataDescriptor page);


        // Check if page_data_id has existing page, if it does call try_get_page_metadata
        // When new page metadata page needed:
        // - Grab entry from root pages
        // - Allocate page slot
        // - initialize with swap_location=0x1FFFFF
        // - add all 1024 metadata entries to linked list
        // - Set next free page data id to one past end of this page as high-water mark
        //
        // This also pins it in, UNPIN AS ABOVE!!
        // either grabs it directly from existing metadata page, or allocates a new one
        Expect<PageMetadata *> try_alloc_metadata_page(uint32_t page_data_id);


        // Check if next free page data id has an existing entry in root pages
        // when new page metadata page needed:
        // - call try_alloc_metadata_page
        // When existing free metadata:
        // - Ensure page metadata page is paged in
        // - Get entry corresponding to next free page data
        // - return
        // Only for user data pages, not page metadata pages
        // This also pins the metadata! UNPIN AS ABOVE!
        Expect<PageMetadata *> try_alloc_data_metadata(uint32_t &page_data_id_out);

        // only for half allocated pages that aren't initialized
        void free_raw_data_metadata(uint32_t page_data_id, PageMetadata *metadata);


        // Should only be called by try_ensure_paged_in routine
        // Only here for forwarding to the correct swapper
        Expect<> try_do_swap_in(PageDataDescriptor page, void *page_raw_data);

        // same thing, only here for forwarding to correct swapper
        Expect<> try_do_swap_out(PageDataDescriptor page, const void *page_raw_data);
    };
} // Hamster

