//
// Created by tin on 2026-11-23.
//

#pragma once

#include "backing_store.hpp"
#include "bitset.hpp"
#include "constants.hpp"
#include "memory_pool.hpp"
#include "misc/error.hpp"
#include "misc/permissions.hpp"

namespace Hamster {
    class PageDataDescriptor {
    public:
        static const PageDataDescriptor INVALID;

        // Default construct an INVALID page
        constexpr PageDataDescriptor()
            : PageDataDescriptor(0, Permissions::WRITE | Permissions::EXECUTE, false, 0) {
        }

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

        uint32_t page_data_id: 24;
        uint32_t perms: 3;
        uint32_t is_cow: 1;

        // 0 == none, 1 == default, 2+ == other
        uint32_t backing_store_id: 4;
    };

    // that thing should be cheap always
    static_assert(std::is_trivially_copy_assignable_v<PageDataDescriptor>);
    static_assert(std::is_trivially_copy_constructible_v<PageDataDescriptor>);
    static_assert(std::is_trivially_move_assignable_v<PageDataDescriptor>);
    static_assert(std::is_trivially_move_constructible_v<PageDataDescriptor>);
    static_assert(std::is_trivially_destructible_v<PageDataDescriptor>);


    constexpr PageDataDescriptor PageDataDescriptor::INVALID;

    template<>
    inline constexpr const PageDataDescriptor &error_val<PageDataDescriptor> = PageDataDescriptor::INVALID;

    class PageManager {
        /*
         * abstracts a 64GB flat memory space that is swapped in and out on demand
         */

    public:
        // No backing store at all
        static constexpr uint8_t BACKING_STORE_NONE = 0;
        // Use the system default
        static constexpr uint8_t BACKING_STORE_DEFAULT = 1;


        /**
         * Construct the Page Manager
         *
         * Calculate the size of the blocks with functions below
         *
         * @param num_slots The number of physical RAM slots
         * @param slot_pool The pool where pages are stored
         * @param metadata_block The block of memory where metadata will go
         */
        PageManager(Size num_slots, Byte *slot_pool, Byte *metadata_block);

        // Calculate the memory block sizes above

        static constexpr Size slot_pool_size(Size num_slots);

        static constexpr Size metadata_block_size(Size num_slots);

        static constexpr Size NUM_SLOTS_MAX = 65536; // leave one for zero page value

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


        /**
         * Create a new page descriptor for a page on a backing store
         * The resulting page will be marked as swapped out, and will
         * retrieve from the specified location on first access.
         *
         * @param perms The permissions of the new handle
         * @param is_shared Whether the page should be a shared page, or an anonymous page
         * @param backing_store_id The swap device to use. May be `BACKING_STORE_NONE` or `BACKING_STORE_DEFAULT`
         * @param backing_store_target The location in the swap
         * @return The new page
         * @retval EAGAIN Would need to swap something out to make space
         * @retval ENOMEM Nothing left to allocate
         */
        Expect<PageDataDescriptor> try_alloc_backed_page(Permissions perms = Permissions::RW, bool is_shared = false, uint8_t backing_store_id = 1, uint32_t backing_store_target = BackingStore::SWAP_LOC_AUTO);

        /**
         * Allocate an anonymous zero page.
         *
         * @param perms The permissions of the zero page
         * @param is_cow Whether to make the zero page Copy on Write or Shared
         * @return the page
         * @retval EAGAIN Would need to wait for more memory. Try again.
         * @retval ENOMEM Nothing left to allocate
         */
        Expect<PageDataDescriptor> try_alloc_zero_page(Permissions perms, bool is_cow = true);

        /**
         * Copies a page, either sharing it or marking it as CoW, without blocking
         *
         * This will split up any pinned CoW pages
         *
         * @param page The page to copy
         * @return The new page
         * @retval EAGAIN Would need to swap in the page, or swap something out to make space
         * @retval ENOMEM Page refcount is full, and page is a shared page (not CoW)
         * @retval EFAULT Page is explicitly invalidated
         */
        Expect<PageDataDescriptor> try_copy_page(PageDataDescriptor& page);

        /**
         * Free a page, without blocking
         *
         * @param page The page to free
         * @retval EAGAIN Would need to swap in the page metadata
         * @retval EFAULT Invalid page
         */
        Expect<> try_free_page(PageDataDescriptor &page);


        /**
         * Pin the page in
         * This will split up any CoW/zero pages
         *
         * @param page The page to pin
         * @param required_perms The requested permissions that are needed
         * @return A pointer to the start of the page's data. Holds PAGE_SIZE bytes.
         * @retval EAGAIN Not enough page slots to do without blocking.
         * @retval EACCES Page does not have required permissions
         * @retval EFAULT Invalid page
         */
        Expect<void *> try_pin_page(PageDataDescriptor &page, Permissions required_perms = Permissions::RW);

        /**
         * Unpin a pinned page from above
         *
         * Undefined if page was not pinned
         *
         * @param page The page to unpin
         * @retval EAGAIN Need to page in the metadata
         * @retval EFAULT invalid page
         */
        Expect<> try_unpin_page(PageDataDescriptor page);


        /**
         * For a shared page (not CoW), invalidate it such that other handles can't use it anymore.
         * For a CoW page, this will do nothing.
         *
         * Note that this function preserves the page's data and backing store, only invalidating the *other* handles that point to the same page.
         *
         * @param page The page to invalidate
         * @retval EFAULT invalid page
         * @retval EAGAIN Need to block
         */
        Expect<> try_unshare_page(PageDataDescriptor &page);


        /**
         * Register a backing store to the page manager
         *
         * @param backing_store The backing store to register
         * @return The backing store ID to use.
         * @retval ENOMEM Backing store slots full
         */
        Expect<uint8_t> register_backing_store(BackingStore *backing_store);

        /**
         * Remove a backing store.
         *
         * Undefined if pages are still using the backing store.
         *
         * TODO: refcount the backing store to prevent dangling references to a backing store.
         *
         * @param backing_store_id The backing store to unregister
         */
        void unregister_backing_store(uint8_t backing_store_id);


    private:
        struct PageDataMetadataPage {
            union Entry {
                // This is used only when the page is currently in memory, and
                // not swapped out
                struct {
                    uint32_t refcount: 10;
                    // whether the page is completely swapped out
                    // May be 0 when the page has a swap
                    // operation in progress, or it is a zero page
                    uint32_t is_swapped: 1; // = 0

                    // the lower 16 bits go in the swap_location_lower16_table
                    // when the page is in ram, so we can put the data slot
                    // index here
                    uint32_t swap_location_upper5: 5;

                    // The index of the physical data slot
                    // special state: 0xFFFF zero page
                    uint32_t data_slot_index: 16;
                } paged_in;

                // this is when the page is swapped out
                struct {
                    uint32_t refcount: 10;
                    uint32_t is_swapped: 1; // = 1

                    // special state: 0x1FFFFF explicitly invalid
                    // special state: 0x1FFFFE unspecified swap location
                    uint32_t swap_location: 21;
                } swapped_out;

                // When the page in question is not used yet
                struct {
                    uint32_t next_free: 24;
                } unallocated;
            };

            Entry entries[1024];
        };

        using PageMetadata = PageDataMetadataPage::Entry;
        using PageData = uint8_t[PAGE_SIZE];

        // Marks a zero page that hasn't been touched yet
        static constexpr uint16_t DATA_SLOT_ZERO_PAGE = 0xFFFF;

        const Size num_slots;

        // SLOW memory

        MemoryPool<PageData> page_slot_pool;

        // FAST memory

        // The first available page data ID, start of a forward
        // linked list intrusive allocator (in .unallocated of
        // PageMetadata)
        uint32_t first_free_page_data_id;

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

        // Pin refcounts
        // Indexed by page_slot_id
        uint8_t *pin_counts; // size [num_slots]


        // Stores backing stores 2-15
        StaticMemoryPool<BackingStore *, 14> backing_store_pool;
        // backing store 1
        BackingStore *default_backing_store;


        // Layer 1: data structure management

        uint32_t page_slot_data_id_get(uint16_t page_slot_id) const;

        void page_slot_data_id_set(uint16_t page_slot_id, uint32_t page_data_id) const;

        uint8_t backing_store_id_get(uint16_t page_slot_id) const;

        void backing_store_id_set(uint16_t page_slot_id, uint8_t swapper_id) const;

        Expect<uint16_t> try_alloc_raw_page_slot();

        void free_raw_page_slot(uint16_t page_slot_id);

        PageData *get_page_slot_data(uint16_t page_slot_id);

        Expect<> pin_page_slot(uint16_t page_slot_id) const;

        void unpin_page_slot(uint16_t page_slot_id) const;

        bool is_slot_pinned(uint16_t page_slot_id) const;

        // Raw swap management

        Expect<> try_do_swap_in(uint8_t backing_store_id, PageData *page_data, uint32_t source_location);

        Expect<Index> try_do_swap_out(uint8_t backing_store_id, const PageData *page_data, uint32_t target_location);

        Expect<> try_do_mark_swap_unused(uint8_t backing_store_id, uint32_t location);

        // returns pointer to the backing store pointer for mutability
        Expect<BackingStore **> get_backing_store(uint8_t id);


        // Layer 2: Page slot + metadata


        // Allocates a page slot, and marks it as paged in. Does not actually do
        // the swap in operation
        //
        // metadata must be pinned
        // !! LEAVES THE DATA UNINITIALIZED !!
        Expect<uint16_t> try_alloc_page_slot(PageDataDescriptor page, PageMetadata *metadata);

        // Frees a page slot, and marks the page
        // as swapped out
        //
        // This does not actually do the swap
        // operation, it just immediately discards
        // the page data and marks it as swapped out
        //
        // Metadata must be pinned
        void free_page_slot(PageMetadata *metadata);

        // Expects the page to have an existing slot of data, and
        // not be a zero page
        Expect<> try_swap_out(PageDataDescriptor page, PageMetadata *metadata);

        // Expects the page to have an existing slot of data, and
        // already be marked as swap busy. Overwrites the data.
        Expect<> try_swap_in(PageDataDescriptor page, const PageMetadata *metadata);

        // Must not be a zero page
        Expect<> try_mark_swap_unused(PageDataDescriptor page, const PageMetadata *metadata);


        // Layer 3: Ensure paged in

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
        Expect<PageData *> try_get_page_data(PageDataDescriptor page, PageMetadata *metadata);


        // Layer 5: Get existing metadata

        // Pins the metadata page in, PLEASE UNPIN!!!
        // will not allocate a new metadata page for nonexistent ID
        // This will use at most 1 page slot.
        Expect<PageMetadata *> try_get_page_metadata(PageDataDescriptor page);

        // Unpins the page metadata obtained above
        // Note this unpins the page's metadata page, not unpin the page itself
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
        Expect<PageMetadata *> try_alloc_page_metadata(uint32_t &page_data_id_out);


        // Layer 7: Page allocation
        // Allocates a new zero page (without a real page slot)
        // Pops off the forward linked list, checks for ID 0 (OOM)
        //
        // The metadata result will be pinned. UNPIN!
        //
        // This will use at most 1 page slot
        //try_alloc_zero_page (declared above)
        Expect<PageDataDescriptor> try_alloc_zero_page(PageMetadata *&metadata_out, Permissions perms, bool is_cow = true);


        // Layer 8: CoW

        // deep copies if refcount > 1, does nothing if refcount == 1 or if page is not CoW
        //
        // Also allocates real page for zero pages
        // If this indeed splits, then it will unpin the
        // metadata and reassign the new (pinned) one.
        //
        // This will use at most 3 page slots.
        Expect<> try_cow_split_if_needed(PageDataDescriptor &page, PageMetadata *&metadata);


        // Layer 9: Writable page data

        // Gets page data usable for writing
        // Marks it as dirty, and performs CoW if necessary
        // This will use at most 3 page slots.
        Expect<PageData *> try_get_page_data_write(PageDataDescriptor &page, PageMetadata *&metadata);
    };
} // Hamster


#include "page_manager_impl.inl"
