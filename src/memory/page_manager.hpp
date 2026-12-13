//
// Created by tin on 2026-11-23.
//

#pragma once

#include <assert.h>
#include <cstring>
#include <debug/debug.h>

#include "backing_store.hpp"
#include "bitset.hpp"
#include "constants.hpp"
#include "memory_pool.hpp"
#include "misc/error.hpp"
#include "misc/panic.hpp"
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
            const bool is_cow = true, const uint8_t backing_store_id = 1)
            : page_data_id(page_data_id), perms(perms), is_cow(is_cow), backing_store_id(backing_store_id) {
        }

        uint32_t page_data_id : 24;
        uint32_t perms : 3;
        uint32_t is_cow : 1;

        // 0 == none, 1 == default, 2+ == other
        uint32_t backing_store_id : 4;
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
        using PageData = uint8_t[PAGE_SIZE];

        // Marks a zero page that hasn't been touched yet
        static constexpr uint16_t DATA_SLOT_ZERO_PAGE = 0xFFFF;


    public:

        // No backing store at all
        static constexpr uint8_t BACKING_STORE_NONE = 0;
        // Use the system default
        static constexpr uint8_t BACKING_STORE_DEFAULT = 1;



        PageManager(void *page_block, Size page_block_size, void *metadata_block, Size metadata_size);



        // Layer 10: Public API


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


        //  will use at most 1 page slot (for the metadata)
        /**
         * Create a new zeroed out page, without blocking
         *
         * @param perms The permissions of the new handle
         * @param is_shared Whether the page should be a shared page, or an anonymous page
         * @param backing_store_id The swap device to use. May be `BACKING_STORE_NONE` or `BACKING_STORE_DEFAULT`
         * @param backing_store_target The location in the swap
         * @return The new page
         * @retval EAGAIN Would need to swap something out to make space
         * @retval ENOMEM Nothing left to allocate
         */
        Expect<PageDataDescriptor> try_alloc_page(Permissions perms = Permissions::RW, bool is_shared = false, uint8_t backing_store_id = 1, uint32_t backing_store_target = BackingStore::SWAP_LOC_AUTO);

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
        // SLOW memory

        MemoryPool<PageData> page_slot_pool;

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
        Bitset clock_bitset;
        uint16_t clock_hand;

        // A separate bitset of pinned pages
        // Also separated on its own, since the CLOCK routine needs
        // to efficiently scan for unpinned pages
        Bitset pinned_bitset;

        // These bitsets are indexed the same way

        // whether the page has been changed in memory since
        // swapping in
        Bitset dirty_bitset;

        // if a swap operation is in progress
        Bitset swap_busy_bitset;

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
        uint8_t *backing_store_ids; // size [num_slots / 2]




        // Layer 0: data structure management

        uint32_t page_slot_data_id_get(uint16_t page_slot_id) const;
        void page_slot_data_id_set(uint16_t page_slot_id, uint32_t page_data_id);

        uint8_t backing_store_id_get(uint16_t page_slot_id) const;
        void backing_store_id_set(uint16_t page_slot_id, uint8_t swapper_id);

        Expect<uint16_t> try_alloc_raw_page_slot();
        void free_raw_page_slot(uint16_t slot_id);
        PageData *get_page_slot_data(uint16_t slot_id);

        // Raw swap management

        // Should only be called by try_ensure_paged_in routine
        // Only here for forwarding to the correct backing store
        Expect<> try_do_swap_in(PageDataDescriptor page, void *page_raw_data);

        // same thing, only here for forwarding to correct backing store
        Expect<> try_do_swap_out(PageDataDescriptor page, const void *page_raw_data);







        // Layer 1: Page slot + metadata


        // Allocates a page slot, and marks it as paged in. Does not actually do
        // the swap in operation
        //
        // metadata must be pinned
        // !! LEAVES THE DATA UNINITIALIZED !!
        Expect<uint16_t> try_alloc_page_slot(PageDataDescriptor page, PageMetadata *metadata);

        // Frees a page slot through metadata, and marks the page
        // as swapped out
        //
        // This does not actually do the swap
        // operation, it just immediately discards
        // the page data and marks it as swapped out
        //
        // Metadata must be pinned
        void free_page_slot(PageMetadata *metadata);






        // Layer 2: Ensure paged in

        // If page is not in memory:
        // - Allocate a raw page slot
        // - swap in
        //
        // Attempts to swap in if page is not in memory already
        // Takes both a page descriptor and page metadata, so that we know both,
        // the page ID/swap settings and the page metadata
        // without calling try_get_page_metadata a bunch
        // The metadata must be pinned!
        //
        // This will use at most 1 page slot.
        // page slot, and the page is valid
        Expect<> try_ensure_paged_in(PageDataDescriptor page, PageMetadata *metadata);






        // Layer 4: Read-only page data access

        // calls try_ensure_paged_in
        // Metadata must be pinned
        //
        // If page_data_id is from 0-15, then it will return the root page
        // data
        //
        // Uses at most 1 page slot
        Expect<uint8_t *> try_get_page_data(PageDataDescriptor &page, Permissions required_perms, PageMetadata *&metadata);



        // Layer 5: Get existing metadata

        // Pins the metadata page in, PLEASE UNPIN!!!
        // will not allocate a new metadata page for nonexistent ID
        // This will use at most 1 page slot.
        Expect<PageMetadata *> try_get_page_metadata(PageDataDescriptor page);

        // Unpins the page metadata obtained above
        void unpin_page_metadata(PageDataDescriptor page);




        // Layer 6: Creating metadata

        // Check if page_data_id has existing page, if it does call try_get_page_metadata
        // When new page metadata page needed:
        // - Grab metadata page's metadata from root pages
        // - Allocate page slot
        // - initialize with swap_location default
        // - add all 1024 metadata entries to linked list
        // - Note last element in linked list will point to one past the
        // end of this page, as a high-water mark
        // - If we manage to reach page ID 0xFFFFFF, then we point it to page ID 0
        //
        // This also pins it in, UNPIN AS ABOVE!!
        // either grabs it directly from existing metadata page, or allocates a new one
        // This will use at most 1 page slot.
        Expect<PageMetadata *> try_get_or_alloc_page_metadata(uint32_t page_data_id);


        // Layer 7: Allocating pages

        // Allocates a new zero page (without a real page slot)
        // This will use at most 1 page slot
        Expect<PageDataDescriptor> try_alloc_zero_page(Permissions perms, bool is_cow = true, uint8_t backing_store_id = BACKING_STORE_DEFAULT, uint32_t backing_store_location = BackingStore::SWAP_LOC_AUTO);



        // Layer 8: CoW

        // deep copies if refcount > 1, does nothing if refcount == 1 or if page is not CoW
        // Also allocates real page for zero pages
        // If this indeed splits, then it will unpin the
        // metadata and reassign the new (pinned) one
        // This will use at most 3 page slots.
        Expect<> try_cow_split_if_needed(PageDataDescriptor &page, PageMetadata *&metadata);





        // Layer 9: Writable page data

        // Gets page data usable for writing
        // Marks it as dirty, and performs CoW if necessary
        // This will use at most 3 page slots.
        Expect<PageData *> try_get_page_data_write(PageDataDescriptor &page, PageMetadata &metadata);









        // Call try_get_or_alloc_page_metadata on the first free page data id
        // Then pop from linked list
        // also checks for page ID 0, as that is invalid and signals end of 64GiB
        //
        // Only for user data pages, not page metadata pages
        // This also pins the metadata! UNPIN AS ABOVE!
        // Uses up to 1 page slot
        Expect<PageMetadata *> try_alloc_data_metadata(uint32_t &page_data_id_out);

        // only for half allocated pages that aren't initialized
        void free_raw_data_metadata(uint32_t page_data_id, PageMetadata *metadata);

    };


    inline PageManager::PageManager(void *page_block, Size page_block_size, void *metadata_block, Size metadata_size) {
    }

    inline Expect<> PageManager::try_read(PageDataDescriptor page, const Offset page_offset, void *const buf, const Size size) {
        Expect<> res = {};


        Expect<PageMetadata *> metadata = try_get_page_metadata(page);
        if (!metadata.is_ok()) {
            return error;
        }

        // note this will never change `page` or `metadata` since we are not
        // writing
        Expect<uint8_t *> page_data = try_get_page_data(page, Permissions::READ, metadata);
        if (!page_data.is_ok()) {
            res = error;
            goto cleanup_metadata;
        }

        memcpy(buf, page_data + page_offset, size);


    cleanup_metadata:
        unpin_page_metadata(page);

        return res;
    }

    inline Expect<> PageManager::try_write(PageDataDescriptor &page, const Offset page_offset, const void *const buf, const Size size) {
        Expect<> res = {};


        Expect<PageMetadata *> metadata = try_get_page_metadata(page);
        if (!metadata.is_ok()) {
            return error;
        }

        Expect<uint8_t *> page_data = try_get_page_data(page, Permissions::WRITE, metadata);
        if (!page_data.is_ok()) {
            res = error;
            goto cleanup_metadata;
        }

        memcpy(page_data + page_offset, buf, size);


    cleanup_metadata:
        unpin_page_metadata(page);

        return res;
    }

    inline Expect<> PageManager::try_do_swap_in(const PageDataDescriptor page, void *const page_raw_data) {
        // TODO real swapping
        (void)page;
        (void)static_cast<void *>(page_raw_data);
        (void)static_cast<void *>(this);
        return Error::NOTSUP;
    }

    inline Expect<> PageManager::try_do_swap_out(const PageDataDescriptor page, const void *page_raw_data) {
        (void)page;
        (void)page_raw_data;
        (void)static_cast<void *>(this);
        return Error::NOTSUP;
    }

    inline Expect<> PageManager::try_ensure_paged_in(PageDataDescriptor page, PageMetadata *metadata) {
        if (is_page_fully_paged_in(metadata)) {
            // nothing to do, paged in already
            return {};
        }

        uint16_t page_slot;

        if (!is_page_swapping(metadata)) {
            // start swapping into a fresh block

            if (metadata->swapped_out.swap_location == BackingStore::SWAP_LOC_POISON) {
                // explicitly invalid page
                return Error::FAULT;
            }

            // allocate a raw slot
            Expect<uint16_t> new_slot_id = try_alloc_page_slot(page, metadata);
            if (!new_slot_id.is_ok()) {
                return error;
            }

            page_slot = new_slot_id;

            // mark swap as started
            swap_busy_bitset.set(page_slot);
        } else {
            // already in progress
            page_slot = metadata->paged_in.data_slot_index;
        }

        uint8_t *raw_page_data = get_page_slot_data(page_slot);
        if (!try_do_swap_in(page, raw_page_data).is_ok()) {
            if (error == Error::AGAIN) {
                // is fine, just need to block
                return Error::AGAIN;
            }

            // abort swap, something happened
            // TODO log this failure

            // Poison the page with explicitly invalid
            free_page_slot(metadata);
            assert(metadata->swapped_out.is_swapped);
            metadata->swapped_out.swap_location = BackingStore::SWAP_LOC_POISON;

            return error;
        }

        // swap is done!
        swap_busy_bitset.clear(page_slot);
        return {};
    }

    inline Expect<uint8_t *> PageManager::try_get_page_data(PageDataDescriptor &page, const Permissions required_perms,
                                                            PageMetadata *&metadata) {

        static uint8_t zero_page[PAGE_SIZE] = {};

        if (page.get_perms() == (Permissions::WRITE | Permissions::EXECUTE)) {
            // WX is the invalid state
            return Error::FAULT;
        }

        if (!page.get_perms().check(required_perms)) {
            return Error::ACCES;
        }

        // check first if we have enough available
        // pages
        // we will need up to three in worst case
        if (page_slot_pool.get_num_free() < 3) {
            //TODO some logic to narrow down check,
            // so you can potentially get data
            // when only 1-2 left

            return Error::AGAIN;
        }

        if (!try_ensure_paged_in(page, metadata).is_ok()) {
            return error;
        }

        assert(is_page_fully_paged_in(metadata));

        const uint16_t page_slot_id = metadata->paged_in.data_slot_index;

        if (required_perms.check(Permissions::WRITE)) {
            // only cow if writing
            if (!try_cow_split_if_needed(page, metadata).is_ok()) {
                return error;
            }

            dirty_bitset.set(page_slot_id);
        }

        assert(is_page_fully_paged_in(metadata));


        // note that the write check above will split any
        // zero pages for writing operation
        if (page_slot_id == DATA_SLOT_ZERO_PAGE) {
            // zero page state
            return zero_page;
        }

        clock_bitset.set(page_slot_id);

        return get_page_slot_data(page_slot_id);
    }

    inline Expect<> PageManager::try_cow_split_if_needed(PageDataDescriptor &page, PageMetadata *&metadata) {
        //TODO preemptive checking of # of free page slots to exit early
        // and not waste resource
        // e.g. if (num_free_page_slots < 3) return Error::AGAIN;

        // this is fine since we use cooperative threading, and there are no yield points
        // in this function
        static uint8_t buf[PAGE_SIZE];

        if (!try_ensure_paged_in(page, metadata).is_ok()) {
            return error;
        }

        if (metadata->paged_in.data_slot_index != DATA_SLOT_ZERO_PAGE && !page.is_cow) { // not zero page or CoW
            // no need to CoW split
            return {};
        }

        if (page.is_cow && metadata->paged_in.refcount == 1) {
            return {};
        }


        // need to deep copy


        // Will need up to two slots: one for new page,
        // one for a potential new metadata page
        if (page_slot_pool.get_num_free() < 2) {
            return Error::AGAIN;
        }


        // Will split the metadata below, if the page is CoW (if the
        // page only has one reference there is no point in freeing it
        // and making an identical metadata)
        const bool should_split_metadata = (metadata->paged_in.refcount > 1);


        Expect<uint8_t *> page_data = try_get_page_data(page, Permissions::READ, metadata);
        if (!page_data.is_ok()) {
            return error;
        }

        // we need to use a buffer right here, since allocating the new page might kick out the old one
        memcpy(buf, page_data, PAGE_SIZE);




        // if the page is not a zero page, we free the old reference,
        // and make it a new (zero) page
        if (should_split_metadata) {
            // note that this page is guaranteed not shared
            // because of the checks above
            Expect<PageDataDescriptor> new_zero_page = try_alloc_page(page.get_perms(), false, BACKING_STORE_DEFAULT, BackingStore::SWAP_LOC_AUTO);
            if (!new_zero_page.is_ok()) {
                return error;
            }

            // is fine, since nothing will swap it
            // out in the meantime, no yield points
            unpin_page_metadata(page);

            // Will never fail, because metadata should
            // still be paged in
            if (!try_free_page(page).is_ok()) {
                panic("cow split error");
            }

            page = new_zero_page;

            Expect<PageMetadata *> new_metadata = try_get_page_metadata(page);

            if (!new_metadata.is_ok()) {
                panic("cow split error");
            }

            metadata = new_metadata;
        }

        // re-initialize metadata
        // Note there is nothing leaked here, since the
        // page is guaranteed a zero page at this point
        metadata->swapped_out = {
            .refcount = 1,
            .is_swapped = true,
            .swap_location = BackingStore::SWAP_LOC_AUTO
        };

        page.backing_store_id = BACKING_STORE_DEFAULT;

        // allocate new page

        Expect<uint16_t> new_page_slot = try_alloc_page_slot(page, metadata);
        if (!new_page_slot.is_ok()) {
            // This should never happen since we already
            // verified we have enough free pages above
            panic("cow split error");
        }

        // initialize slot
        swap_busy_bitset.clear(new_page_slot);

        return {};
    }

    inline Expect<PageManager::PageMetadata *> PageManager::try_get_page_metadata(PageDataDescriptor page) {
        const uint32_t page_data_id = page.page_data_id;

        const uint32_t metadata_page_id = page_data_id >> 10;
        const uint32_t metadata_entry_index = page_data_id & 0x3FF;

        // TODO fix this bad calculation, should only need 1 but the try_get_page_data wants 3
        // try_get_page_data expects 3
        if (page_slot_pool.get_num_free() < 3) {
            return Error::AGAIN;
        }

        PageDataMetadataPage *metadata_page;

        if (page_data_id < 16384) {
            // need to get metadata of a metadata page
            // no need to pin the root page here, since it is permanently in a reserved area
            metadata_page = &root_metadata_pages[metadata_page_id];
        } else {
            // a normal metadata page

            // A descriptor for the metadata page
            PageDataDescriptor metadata_page_desc{metadata_page_id};

            // the metadata of the metadata page (the one in the root pages)
            Expect<PageMetadata *> metadata_page_metadata = try_get_page_metadata(metadata_page_desc);

            // is always OK, since the root pages are in a separate always pinned block
            if (!metadata_page_metadata.is_ok()) {
                panic("Root metadata page access failed!");
            }

            // the raw data of the metadata page
            Expect<uint8_t *> metadata_page_data = try_get_page_data(metadata_page_desc, Permissions::RW, metadata_page_metadata);

            // always clean up the parent metadata (note this really does nothing, but we call it anyway to keep up
            //  with the contract)
            //
            // note that we access it below to pin the metadata page, so there should be
            // no potentially swapping operations between this and there
            unpin_page_metadata(metadata_page_desc);

            if (!metadata_page_data.is_ok()) {
                return error;
            }


            // now, we have a paged in metadata page
            assert (!metadata_page_metadata->paged_in.is_swapped);

            // TODO pin(page_slot)/unpin(page_slot) functions
            // need to pin now
            // note even though we unpinned it above, nothing happened in between so we're good
            // to access the metadata here
            pinned_bitset.set(metadata_page_metadata->paged_in.data_slot_index);

            metadata_page = reinterpret_cast<PageDataMetadataPage *>(metadata_page_data.get());
        }

        assert(metadata_page != nullptr);

        return &metadata_page->entries[metadata_entry_index];
    }

    inline Expect<PageManager::PageMetadata *> PageManager::try_get_or_alloc_page_metadata(uint32_t page_data_id) {
    }

    inline Expect<PageManager::PageMetadata *> PageManager::try_alloc_data_metadata(uint32_t &page_data_id_out) {
    }
} // Hamster

