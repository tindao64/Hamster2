//
// Created by tin on 2026-12-13.
//


#pragma once


#include <cstring>
#include <utility>

#include "backing_store.hpp"
#include "misc/defer.hpp"
#include "misc/panic.hpp"


// Layer 1 of page manager
namespace Hamster {
    inline uint32_t PageManager::page_slot_data_id_get(const uint16_t page_slot_id) const {
        assert(page_slot_id < num_slots);
        uint8_t upper = page_slot_data_id_upper[page_slot_id];
        uint16_t lower = page_slot_data_id_lower[page_slot_id];
        return (upper << 16) | lower;
    }

    inline void PageManager::page_slot_data_id_set(const uint16_t page_slot_id, const uint32_t page_data_id) const {
        assert(page_slot_id < num_slots);
        page_slot_data_id_upper[page_slot_id] = page_data_id >> 16;
        page_slot_data_id_lower[page_slot_id] = page_data_id & 0xFFFF;
    }

    inline uint8_t PageManager::backing_store_id_get(uint16_t page_slot_id) const {
        assert(page_slot_id < num_slots);
        const uint8_t word = backing_store_ids[page_slot_id >> 1];

        const uint8_t shift = (page_slot_id & 1) << 2;

        return (word >> shift) & 0xF;
    }

    inline void PageManager::backing_store_id_set(const uint16_t page_slot_id, const uint8_t swapper_id) const {
        assert(page_slot_id < num_slots);
        assert(swapper_id < 16);
        uint8_t &word = backing_store_ids[page_slot_id >> 1];

        const uint8_t shift = (page_slot_id & 1) << 2;

        const uint8_t mask = (0xF << shift);

        word &= ~mask;
        word |= swapper_id << shift;
    }

    inline Expect<uint16_t> PageManager::try_alloc_raw_page_slot() {
        const Expect<Index> slot_id = page_slot_pool.allocate_index();
        if (!slot_id.is_ok()) {
            return error;
        }

        assert(slot_id < num_slots);

        return slot_id.get();
    }

    inline void PageManager::free_raw_page_slot(uint16_t page_slot_id) {
        assert(page_slot_id < num_slots);

        assert_panic(!is_slot_pinned(page_slot_id), "Attempt to free pinned slot!");
        page_slot_pool.deallocate_index(page_slot_id);
    }

    inline PageManager::PageData *PageManager::get_page_slot_data(uint16_t page_slot_id) {
        assert(page_slot_id < num_slots);

        return page_slot_pool.get_index(page_slot_id);
    }

    inline Expect<> PageManager::pin_page_slot(const uint16_t page_slot_id) const {
        uint8_t &pin_counter = pin_counts[page_slot_id];

        if (pin_counter == 255) {
            return Error::NOMEM;
        }

        ++pin_counter;

        return {};
    }

    inline void PageManager::unpin_page_slot(const uint16_t page_slot_id) const {
        uint8_t &pin_counter = pin_counts[page_slot_id];

        assert_panic(pin_counter > 0, "Attempt unpin not pinned page!");

        --pin_counter;
    }

    inline bool PageManager::is_slot_pinned(const uint16_t page_slot_id) const {
        return pin_counts[page_slot_id] > 0;
    }

    inline Expect<BackingStore **> PageManager::get_backing_store(uint8_t id) {
        if (id == BACKING_STORE_NONE) {
            return Error::FAULT;
        }

        if (id == BACKING_STORE_DEFAULT) {
            return &default_backing_store;
        }

        return backing_store_pool.get_index(id - 2);
    }

    inline Expect<> PageManager::try_do_swap_in(const uint8_t backing_store_id, PageData *page_data, uint32_t source_location) {
        if (backing_store_id == BACKING_STORE_NONE) {
            return Error::FAULT;
        }

        Expect<BackingStore **> backing_store = get_backing_store(backing_store_id);
        if (!backing_store.is_ok()) {
            return error;
        }
        if (*backing_store == nullptr) {
            // TODO: log this
            return Error::FAULT;
        }

        return (*backing_store)->swap_in(source_location, page_data);
    }

    inline Expect<Index> PageManager::try_do_swap_out(const uint8_t backing_store_id, const PageData *page_data, const uint32_t target_location) {
        Expect<BackingStore **> backing_store = get_backing_store(backing_store_id);
        if (!backing_store.is_ok()) {
            return error;
        }
        if (*backing_store == nullptr) {
            // TODO: log this
            return Error::FAULT;
        }

        return (*backing_store)->swap_out(target_location, page_data);
    }

    inline Expect<> PageManager::try_do_mark_swap_unused(const uint8_t backing_store_id, uint32_t location) {
        Expect<BackingStore **> backing_store = get_backing_store(backing_store_id);
        if (!backing_store.is_ok()) {
            return error;
        }

        if (*backing_store == nullptr) {
            if (backing_store_id == BACKING_STORE_DEFAULT) {
                // this is OK, default backing store hasn't been initalized yet
                return {};
            }

            // something seriously went wrong
            panic("attempt to free dangling backing store reference");
        }

        return (*backing_store)->mark_unused(location);
    }
}


// Layer 2
namespace Hamster {
    inline Expect<uint16_t> PageManager::try_alloc_page_slot(const PageDataDescriptor page, PageMetadata *metadata) {
        assert_panic(metadata->swapped_out.is_swapped || metadata->paged_in.data_slot_index == DATA_SLOT_ZERO_PAGE, "Attempt to allocate slot for page that already has!");

        Expect<uint16_t> slot_id = try_alloc_raw_page_slot();
        if (!slot_id.is_ok()) {
            return error;
        }

        if (!metadata->swapped_out.is_swapped) {
            // zero page
            assert(metadata->paged_in.data_slot_index == DATA_SLOT_ZERO_PAGE);

            metadata->swapped_out.swap_location = BackingStore::SWAP_LOC_AUTO;
        }

        swap_location_lower16_table[slot_id] = metadata->swapped_out.swap_location & 0xFFFF;

        clock_bitset.set(slot_id);
        pin_counts[slot_id] = 0;
        dirty_bitset.clear(slot_id);
        swap_busy_bitset.clear(slot_id);
        page_slot_data_id_set(slot_id, page.page_data_id);
        backing_store_id_set(slot_id, page.backing_store_id);

        metadata->paged_in.is_swapped = false;
        metadata->paged_in.data_slot_index = slot_id;

        return slot_id;
    }

    inline void PageManager::free_page_slot(PageMetadata *metadata) {
        if (metadata->swapped_out.is_swapped) {
            // no slot to free
            return;
        }

        const uint16_t slot_id = metadata->paged_in.data_slot_index;
        if (slot_id != DATA_SLOT_ZERO_PAGE) {
            free_raw_page_slot(slot_id);

            metadata->paged_in.data_slot_index = swap_location_lower16_table[slot_id];
        }

        metadata->swapped_out.is_swapped = true;
    }

    inline Expect<> PageManager::try_swap_in(const PageDataDescriptor page, const PageMetadata *metadata) {
        assert(!metadata->paged_in.is_swapped);
        assert(metadata->paged_in.data_slot_index != DATA_SLOT_ZERO_PAGE);
        assert(swap_busy_bitset.get(metadata->paged_in.data_slot_index));

        const uint8_t backing_store_id = page.backing_store_id;


        const uint32_t source_location = metadata->paged_in.swap_location_upper5 << 16 | swap_location_lower16_table[metadata->paged_in.data_slot_index];

        PageData *page_data = get_page_slot_data(metadata->paged_in.data_slot_index);

        return try_do_swap_in(backing_store_id, page_data, source_location);
    }

    inline Expect<> PageManager::try_swap_out(const PageDataDescriptor page, PageMetadata *metadata) {
        assert(!metadata->paged_in.is_swapped);

        uint16_t page_slot_id = metadata->paged_in.data_slot_index;
        assert(page_slot_id != DATA_SLOT_ZERO_PAGE);

        swap_busy_bitset.set(page_slot_id);

        const uint8_t backing_store_id = page.backing_store_id;

        const uint32_t target_location = metadata->paged_in.swap_location_upper5 << 16 | swap_location_lower16_table[page_slot_id];

        const PageData *page_data = get_page_slot_data(page_slot_id);

        const Expect<Index> new_location = try_do_swap_out(backing_store_id, page_data, target_location);
        if (!new_location.is_ok()) {
            return error;
        }

        // update to match

        metadata->paged_in.swap_location_upper5 = new_location >> 16;
        swap_location_lower16_table[page_slot_id] = new_location & 0xFFFF;

        return {};
    }

    inline Expect<> PageManager::try_mark_swap_unused(const PageDataDescriptor page, const PageMetadata *metadata) {
        const uint8_t backing_store_id = page.backing_store_id;

        uint32_t location;

        if (metadata->swapped_out.is_swapped) {
            location = metadata->swapped_out.swap_location;
        } else if (metadata->paged_in.data_slot_index != DATA_SLOT_ZERO_PAGE) {
            uint16_t page_slot_id = metadata->paged_in.data_slot_index;
            location = metadata->paged_in.swap_location_upper5 << 16 | swap_location_lower16_table[page_slot_id];
        } else {
            // zero page
            return {};
        }

        return try_do_mark_swap_unused(backing_store_id, location);
    }
}

// Layer 3
namespace Hamster {
    inline Expect<> PageManager::try_ensure_paged_in(const PageDataDescriptor page, PageMetadata *metadata) {
        const bool is_fully_swapped = metadata->swapped_out.is_swapped;

        uint16_t page_slot;

        if (!is_fully_swapped) {
            if (metadata->paged_in.data_slot_index == DATA_SLOT_ZERO_PAGE) {
                // zero page, skip the busy check
                return {};
            }

            const bool is_swapping = swap_busy_bitset.get(metadata->paged_in.data_slot_index);

            if (!is_swapping) {
                // nothing to do, fully paged in already
                return {};
            }

            // swapping already in progress
            page_slot = metadata->paged_in.data_slot_index;
        } else {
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
        }

        if (!try_swap_in(page, metadata).is_ok()) {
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
}


// Layer 4
namespace Hamster {
    inline Expect<PageManager::PageData *> PageManager::try_get_page_data(
        PageDataDescriptor page, PageMetadata *metadata) {
        static PageData zero_page = {};

        if (page.get_perms() == (Permissions::WRITE | Permissions::EXECUTE)) {
            // WX is the invalid state
            return Error::FAULT;
        }


        // Check for root page before all
        if (page.page_data_id < 16) {
            PageDataMetadataPage *root_page = &root_metadata_pages[page.page_data_id];

            return reinterpret_cast<PageData *>(root_page);
        }

        if (!try_ensure_paged_in(page, metadata).is_ok()) {
            return error;
        }

        assert(!metadata->paged_in.is_swapped);

        const uint16_t page_slot_id = metadata->paged_in.data_slot_index;


        if (page_slot_id == DATA_SLOT_ZERO_PAGE) {
            // zero page state
            return &zero_page;
        }

        // set clock used bit only after, since zero page isn't in slots
        clock_bitset.set(page_slot_id);

        return get_page_slot_data(page_slot_id);
    }
}

// Layer 5
namespace Hamster {
    inline Expect<PageManager::PageMetadata *> PageManager::try_get_page_metadata(const PageDataDescriptor page) {
        const uint32_t page_data_id = page.page_data_id;

        if (page.get_perms() == (Permissions::WRITE | Permissions::EXECUTE)) {
            return Error::FAULT;
        }

        const uint32_t metadata_page_id = page_data_id >> 10;
        const uint32_t metadata_entry_index = page_data_id & 0x3FF;


        PageDataMetadataPage *metadata_page_data;


        // check for root page
        if (metadata_page_id < 16) {
            metadata_page_data = &root_metadata_pages[metadata_page_id];
        } else {
            // getting metadata of data page

            const PageDataDescriptor metadata_page{metadata_page_id};

            Expect<PageMetadata *> metadata_page_metadata = try_get_page_metadata(metadata_page);

            // should never error since it's in root pages
            assert(metadata_page_metadata.is_ok());

            const Expect<PageData *> data = try_get_page_data(metadata_page, metadata_page_metadata);

            if (!data.is_ok()) {
                return error;
            }

            // Pin in the metadata as per the contract
            if (!pin_page_slot(metadata_page_metadata->paged_in.data_slot_index).is_ok()) {
                return error;
            }

            // no need to unpin metadata_page's metadata, since it's in root pages

            metadata_page_data = reinterpret_cast<PageDataMetadataPage *>(data.get());
        }

        assert(metadata_page_data != nullptr);

        return &metadata_page_data->entries[metadata_entry_index];
    }

    inline void PageManager::unpin_page_metadata(const PageDataDescriptor page) {
        const uint32_t page_data_id = page.page_data_id;

        const uint32_t metadata_page_id = page_data_id >> 10;

        if (metadata_page_id < 16) {
            // root page
            return;
        }

        const PageDataDescriptor metadata_page{metadata_page_id};

        Expect<PageMetadata *> metadata_page_metadata = try_get_page_metadata(metadata_page);

        // should never error since it's in root pages
        assert(metadata_page_metadata.is_ok());

        // should already be paged in
        assert(!metadata_page_metadata->paged_in.is_swapped);

        assert(metadata_page_metadata->paged_in.data_slot_index != DATA_SLOT_ZERO_PAGE);

        unpin_page_slot(metadata_page_metadata->paged_in.data_slot_index);
    }
}


// Layer 6
namespace Hamster {
    inline Expect<PageManager::PageMetadata *> PageManager::try_alloc_page_metadata(uint32_t &page_data_id_out) {
        if (first_free_page_data_id == 0) {
            return Error::NOMEM;
        }

        const PageDataDescriptor first_free_page{first_free_page_data_id};
        PageMetadata *first_free_page_metadata;

        const Expect<PageMetadata *> res = try_get_page_metadata(first_free_page);
        if (res.is_ok()) {
            first_free_page_metadata = res;
        } else {
            if (error == Error::AGAIN) {
                // just wait for it to be swapped
                return Error::AGAIN;
            }


            // need to allocate

            if (page_slot_pool.get_num_free() < 1) {
                return Error::AGAIN;
            }

            const uint32_t metadata_page_id = first_free_page_data_id >> 10;

            // If we reach here, it means that the first free page data ID was
            // pointing to a to-be-allocated page, specifically the start of it
            assert((first_free_page_data_id & 0x3FF) == 0);

            const PageDataDescriptor metadata_page{metadata_page_id};

            const Expect<PageMetadata *> metadata_page_metadata = try_get_page_metadata(metadata_page);

            assert(metadata_page_metadata.is_ok());

            // init metadata
            metadata_page_metadata->swapped_out = {
                .refcount = 1,
                .is_swapped = true,
                .swap_location = BackingStore::SWAP_LOC_AUTO
            };


            // allocate and initialize
            const Expect<uint16_t> metadata_page_slot_id = try_alloc_page_slot(metadata_page, metadata_page_metadata);
            // should never happen, since we have checked we have at least one free slot
            assert_panic(metadata_page_slot_id.is_ok(), "Failed to allocate metadata page!");
            PageDataMetadataPage *metadata_page_data = reinterpret_cast<PageDataMetadataPage *>(get_page_slot_data(metadata_page_slot_id));


            // add entries to list
            uint32_t data_id_it = metadata_page_id << 10;
            for (PageMetadata &metadata : metadata_page_data->entries) {
                // note that 0xFFFFFF+1 will truncate to 0, the intended behavior
                metadata.unallocated.next_free = ++data_id_it;
            }

            // pin it in as required by contract
            if (!pin_page_slot(metadata_page_slot_id).is_ok()) {
                // note if we get here nothing is leaked, since we have already initialized
                // the new metadata page, and it will be used next time, since
                // first_free_page_data_id still points to its start
                return error;
            }


            first_free_page_metadata = &metadata_page_data->entries[0];
        }

        page_data_id_out = first_free_page_data_id;

        // advance the linked list
        first_free_page_data_id = first_free_page_metadata->unallocated.next_free;

        return first_free_page_metadata;
    }
}

// Layer 7
namespace Hamster {
    inline Expect<PageDataDescriptor> PageManager::try_alloc_zero_page(PageMetadata *&metadata, const Permissions perms, const bool is_cow) {
        uint32_t new_data_id;
        const Expect<PageMetadata *> new_metadata = try_alloc_page_metadata(new_data_id);
        if (!new_metadata.is_ok()) {
            return error;
        }

        new_metadata->paged_in = {
            .refcount = 1,
            .is_swapped = false,

            // note the lower 16 bits are set directly into the slot by
            // try_alloc_page_slot when we eventually need to allocate a
            // slot
            .swap_location_upper5 = BackingStore::SWAP_LOC_AUTO >> 16,

            .data_slot_index = DATA_SLOT_ZERO_PAGE
        };

        metadata = new_metadata;

        return PageDataDescriptor{new_data_id, perms, is_cow, BACKING_STORE_DEFAULT};
    }
}

// Layer 8
namespace Hamster {
    inline Expect<> PageManager::try_cow_split_if_needed(PageDataDescriptor &page, PageMetadata *&metadata) {
        // global buffer is fine since we use cooperative threading, and there are no yield points in this function
        static uint8_t buf[PAGE_SIZE];

        if (!try_ensure_paged_in(page, metadata).is_ok()) {
            return error;
        }

        // Only split if:
        // - page is a zero page, or
        // - page is CoW and refcount>1
        if (metadata->paged_in.data_slot_index != DATA_SLOT_ZERO_PAGE
            && (!page.is_cow || metadata->paged_in.refcount == 1)) {
            return {};
        }


        // need to deep copy


        // Will need up to two slots: one for new page,
        // one for a potential new metadata page
        if (page_slot_pool.get_num_free() < 2) {
            return Error::AGAIN;
        }


        Expect<PageData *> page_data = try_get_page_data(page, metadata);
        if (!page_data.is_ok()) {
            return error;
        }

        // we need to use a buffer right here, since allocating the new page might kick out the old one
        memcpy(buf, page_data, PAGE_SIZE);


        // Will split the metadata below, if the page is CoW (if the
        // page only has one reference there is no point in freeing it
        // and making an identical metadata)
        //
        // if the page is not a zero page, we free the old reference,
        // and make it a new (zero) page
        if (page.is_cow && metadata->paged_in.refcount > 1) {
            PageMetadata *new_page_metadata;
            Expect<PageDataDescriptor> new_zero_page = try_alloc_zero_page(new_page_metadata, page.get_perms());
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
            metadata = new_page_metadata;
        }

        // set before allocating page slot, so it propagates into slot metadata
        page.backing_store_id = BACKING_STORE_DEFAULT;

        // allocate new page

        const Expect<uint16_t> new_page_slot = try_alloc_page_slot(page, metadata);
        // This should never happen since we already
        // verified we have enough free pages above
        assert_panic(new_page_slot.is_ok(), "cow split error");

        PageData *slot_data = get_page_slot_data(new_page_slot);
        memcpy(slot_data, buf, PAGE_SIZE);

        return {};
    }
}


// Layer 9
namespace Hamster {
    inline Expect<PageManager::PageData *> PageManager::try_get_page_data_write(PageDataDescriptor &page, PageMetadata *&metadata) {
        if (!try_cow_split_if_needed(page, metadata).is_ok()) {
            return error;
        }

        const Expect<PageData *> res = try_get_page_data(page, metadata);
        if (!res.is_ok()) {
            // shouldn't happen
            // TODO log this
            return error;
        }

        assert(!metadata->paged_in.is_swapped);


        uint16_t page_slot = metadata->paged_in.data_slot_index;
        assert_panic(page_slot != DATA_SLOT_ZERO_PAGE, "CoW failed to split zero page!");

        dirty_bitset.set(page_slot);

        return res;
    }
}

// Layer 10 (Public API)
namespace Hamster {
    constexpr Size PageManager::slot_pool_size(Size num_slots) {
        if (num_slots > 65535) {
            num_slots = 65535;
        }
        return num_slots * PAGE_SIZE;
    }

    constexpr Size bitset_size(const Size num_slots) {
        return num_slots / 8;
    }

    constexpr Size PageManager::metadata_block_size(const Size num_slots) {
        // in order of members
        return
            2 * num_slots
            + bitset_size(num_slots)
            + bitset_size(num_slots)
            + bitset_size(num_slots)
            + 16 * sizeof(PageDataMetadataPage)
            + 3 * num_slots
            + num_slots / 2
            + num_slots;
    }


    inline PageManager::PageManager(const Size num_slots, Byte *slot_pool, Byte *metadata_block)
        : num_slots(num_slots),

          page_slot_pool(slot_pool, slot_pool_size(num_slots)),

          first_free_page_data_id(16384), // skip all the metadata pages

          swap_location_lower16_table(reinterpret_cast<uint16_t *>(std::exchange(metadata_block, metadata_block + 2 * num_slots))),
          clock_bitset(std::exchange(metadata_block, metadata_block + bitset_size(num_slots))),
          clock_hand(0),
          dirty_bitset(std::exchange(metadata_block, metadata_block + bitset_size(num_slots))),

          swap_busy_bitset(std::exchange(metadata_block, metadata_block + bitset_size(num_slots))),

          root_metadata_pages(reinterpret_cast<PageDataMetadataPage *>(std::exchange(metadata_block, metadata_block + 16 * PAGE_SIZE))),
          page_slot_data_id_upper(reinterpret_cast<uint8_t *>(std::exchange(metadata_block, metadata_block + num_slots))),

          page_slot_data_id_lower(reinterpret_cast<uint16_t *>(std::exchange(metadata_block, metadata_block + 2 * num_slots))),

          backing_store_ids(reinterpret_cast<uint8_t *>(std::exchange(metadata_block, metadata_block + num_slots / 2))),

          pin_counts(reinterpret_cast<uint8_t *>(std::exchange(metadata_block, metadata_block + num_slots))),

          default_backing_store(nullptr) {
        assert(num_slots >= 32); // basic sanity check, for alignment
        assert((num_slots & (num_slots - 1)) == 0);


        // Initialize root pages
        for (Index page = 0; page < 16; ++page) {
            for (PageMetadata &metadata : root_metadata_pages[page].entries) {
                // mark as unused
                // Don't add to the linked list, since we don't want to allocate these
                metadata.swapped_out = {
                    .refcount = 0,
                    .is_swapped = true,
                    .swap_location = BackingStore::SWAP_LOC_POISON
                };
            }
        }

        // Others don't need initialization, will be initialized when they are used
    }

    inline Expect<> PageManager::try_read(const PageDataDescriptor page, const Offset page_offset, void *const buf, const Size size) {
        Expect<> res = {};

        Expect<PageMetadata *> metadata = try_get_page_metadata(page);
        if (!metadata.is_ok()) {
            return error;
        }

        Expect<PageData *> page_data = try_get_page_data(page, metadata);
        if (!page_data.is_ok()) {
            res = error;
            goto cleanup_metadata;
        }

        // check *after* getting data, to catch invalid page handle before access denied
        if (!page.get_perms().check(Permissions::READ)) {
            res = Error::ACCES;
            goto cleanup_metadata;
        }

        memcpy(buf, &(*page_data)[page_offset], size);


    cleanup_metadata:
        unpin_page_metadata(page);

        return res;
    }

    inline Expect<> PageManager::try_write(PageDataDescriptor &page, const Offset page_offset, const void *const buf, const Size size) {
        Expect<PageMetadata *> metadata = try_get_page_metadata(page);
        if (!metadata.is_ok()) {
            return error;
        }
        DEFER(cleanup_metadata, {
            unpin_page_metadata(page);
        });

        if (!page.get_perms().check(Permissions::WRITE)) {
            return Error::ACCES;
        }

        Expect<PageData *> page_data = try_get_page_data_write(page, metadata);
        if (!page_data.is_ok()) {
            return error;
        }

        memcpy(&(*page_data)[page_offset], buf, size);

        return {};
    }

    inline Expect<PageDataDescriptor> PageManager::try_alloc_backed_page(const Permissions perms, bool is_shared, uint8_t backing_store_id, uint32_t backing_store_target) {
        PageMetadata *metadata;

        Expect<PageDataDescriptor> page = try_alloc_zero_page(metadata, perms, !is_shared);
        if (!page.is_ok()) {
            return error;
        }

        // We can overwrite this since zero page owns nothing
        metadata->swapped_out = {
            .refcount = 1,
            .is_swapped = true,
            .swap_location = backing_store_target
        };

        page.get().backing_store_id = backing_store_id;

        unpin_page_metadata(page);

        return page;
    }

    inline Expect<PageDataDescriptor> PageManager::try_alloc_zero_page(Permissions perms, bool is_cow) {
        PageMetadata *metadata;

        Expect<PageDataDescriptor> page = try_alloc_zero_page(metadata, perms, is_cow);
        if (!page.is_ok()) {
            return error;
        }

        unpin_page_metadata(page);

        return page;
    }

    inline Expect<PageDataDescriptor> PageManager::try_copy_page(PageDataDescriptor &page) {
        Expect<PageMetadata *> metadata = try_get_page_metadata(page);
        if (!metadata.is_ok()) {
            return error;
        }
        DEFER(cleanup_metadata, {
            unpin_page_metadata(page);
        });


        if (metadata->paged_in.refcount == 1023) {
            // Refcount full

            if (!page.is_cow) {
                // Cannot split a shared page
                return Error::NOMEM;
            }

            // split up the page, but also reference it because
            // we want to try to split up any pages used repeatedly for
            // copying, instead of CoW splitting every single time
            if (!try_cow_split_if_needed(page, metadata).is_ok()) {
                return error;
            }
        }

        assert(metadata->paged_in.refcount < 1023);

        ++metadata->paged_in.refcount;

        // Split up pinned CoW pages

        // skip swapped pages
        if (page.is_cow && !metadata->paged_in.is_swapped) {
            uint16_t page_slot_id = metadata->paged_in.data_slot_index;

            // skip zero and unpinned pages
            if (page_slot_id != DATA_SLOT_ZERO_PAGE && is_slot_pinned(page_slot_id)) {
                // Here, we must preserve the original
                // page, and return a new one split off of
                // it, instead of splitting the original
                PageDataDescriptor new_page = page;
                PageMetadata *new_metadata = metadata;
                if (!try_cow_split_if_needed(new_page, new_metadata).is_ok()) {
                    return error;
                }

                return new_page;
            }
        }


        return page;
    }

    inline Expect<> PageManager::try_free_page(PageDataDescriptor &page) {
        Expect<PageMetadata *> metadata = try_get_page_metadata(page);
        if (!metadata) {
            return error;
        }
        DEFER(cleanup_metadata, {
            unpin_page_metadata(page);
        });

        --metadata->paged_in.refcount;
        if (metadata->paged_in.refcount > 0) {
            // done, no additional cleanup
            return {};
        }
        // Increment it again if something fails
        DEFER(refcount_inc, {
            ++metadata->paged_in.refcount;
        });

        if (!try_mark_swap_unused(page, metadata).is_ok()) {
            return error;
        }

        if (!metadata->swapped_out.is_swapped) {
            free_page_slot(metadata);
        }

        // done

        // cleanup manually before invalidating
        unpin_page_metadata(page);
        cleanup_metadata.cancel();

        page = PageDataDescriptor::INVALID;
        refcount_inc.cancel();

        return {};
    }

    inline Expect<void *> PageManager::try_pin_page(PageDataDescriptor &page, const Permissions required_perms) {
        Expect<PageMetadata *> metadata = try_get_page_metadata(page);
        if (!metadata.is_ok()) {
            return error;
        }
        DEFER(cleanup_metadata, {
            unpin_page_metadata(page);
        });

        if (!page.get_perms().check(required_perms)) {
            return Error::ACCES;
        }

        // Split up any CoW pages, to ensure that this page is the sole owner of
        // its data, and won't be split up
        Expect<PageData *> page_data = try_get_page_data_write(page, metadata);
        if (!page_data.is_ok()) {
            return error;
        }

        assert_panic(!metadata->paged_in.is_swapped, "failed to cow split while pinning page");

        const uint16_t page_slot_id = metadata->paged_in.data_slot_index;

        assert_panic(page_slot_id != DATA_SLOT_ZERO_PAGE, "cow split failed to split zero page while pinning page");

        if (!pin_page_slot(page_slot_id).is_ok()) {
            return error;
        }

        return page_data.get();
    }

    inline Expect<> PageManager::try_unpin_page(PageDataDescriptor page) {
        Expect<PageMetadata *> metadata = try_get_page_metadata(page);
        if (!metadata.is_ok()) {
            return error;
        }
        DEFER(cleanup_metadata, {
            unpin_page_metadata(page);
        });


        // Should be pinned, so should be paged in
        assert_panic(!metadata->paged_in.is_swapped);

        uint16_t page_slot_id = metadata->paged_in.data_slot_index;

        assert_panic(page_slot_id != DATA_SLOT_ZERO_PAGE);

        unpin_page_slot(page_slot_id);

        return {};
    }

    inline Expect<> PageManager::try_unshare_page(PageDataDescriptor &page) {
        Expect<PageMetadata *> metadata = try_get_page_metadata(page);
        if (!metadata.is_ok()) {
            return error;
        }
        DEFER(cleanup_metadata, {
            unpin_page_metadata(page);
        });

        if (page.is_cow || metadata->paged_in.refcount == 1) {
            return {};
        }


        // make a new page and transfer data
        PageMetadata *new_metadata;
        Expect<PageDataDescriptor> new_page = try_alloc_zero_page(new_metadata, page.perms, false);
        if (!new_page.is_ok()) {
            return error;
        }
        DEFER(cleanup_new_metadata, {
            unpin_page_metadata(new_page);
        });


        const PageMetadata old_metadata = *metadata;

        *new_metadata = old_metadata;
        // preserve everything else
        new_metadata->paged_in.refcount = 1;


        assert(metadata->paged_in.refcount > 1);
        --metadata->paged_in.refcount;

        // invalidate the old page metadata
        // note nothing is leaked here, since we transfer ownership
        // to the new page metadata
        metadata->swapped_out.is_swapped = true;
        metadata->swapped_out.swap_location = BackingStore::SWAP_LOC_POISON;


        // manually free old metadata before reassigning
        unpin_page_metadata(page);
        cleanup_metadata.cancel();

        page = new_page;
        return {};
    }


    inline Expect<uint8_t> PageManager::register_backing_store(BackingStore *backing_store) {
        Expect<Index> id = backing_store_pool.allocate_index();

        if (!id.is_ok()) {
            return error;
        }

        *backing_store_pool.get_index(id) = backing_store;

        return id.get() + 2;
    }

    inline void PageManager::unregister_backing_store(const uint8_t backing_store_id) {
        // TODO: Check if any pages are using this backing store
        backing_store_pool.deallocate_index(backing_store_id - 2);
    }
}
