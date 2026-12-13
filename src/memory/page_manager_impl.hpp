//
// Created by tin on 2026-12-13.
//


#pragma once


#include "page_manager.hpp"


// Layer 1 of page manager
namespace Hamster {
    inline uint32_t PageManager::page_slot_data_id_get(uint16_t page_slot_id) const {
    }

    inline void PageManager::page_slot_data_id_set(uint16_t page_slot_id, uint32_t page_data_id) {
    }

    inline uint8_t PageManager::backing_store_id_get(uint16_t page_slot_id) const {
    }

    inline void PageManager::backing_store_id_set(uint16_t page_slot_id, uint8_t swapper_id) {
    }

    inline Expect<uint16_t> PageManager::try_alloc_raw_page_slot() {
    }

    inline void PageManager::free_raw_page_slot(uint16_t slot_id) {
    }

    inline PageManager::PageData * PageManager::get_page_slot_data(uint16_t slot_id) {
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
}


// Layer 2
namespace Hamster {
    inline Expect<uint16_t> PageManager::try_alloc_page_slot(PageDataDescriptor page, PageMetadata *metadata) {

    }

    inline void PageManager::free_page_slot(PageMetadata *metadata) {

    }
}

// Layer 3
namespace Hamster {
    inline Expect<> PageManager::try_ensure_paged_in(PageDataDescriptor page, PageMetadata *metadata) {
        const bool is_fully_swapped = metadata->swapped_out.is_swapped;

        uint16_t page_slot;

        if (!is_fully_swapped) {
            const bool is_swapping = swap_busy_bitset.get(metadata->paged_in.data_slot_index);

            if (!is_swapping) {
                // nothing to do, fully paged in already
                return {};
            }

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

        PageData *raw_page_data = get_page_slot_data(page_slot);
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
}


// Layer 4
namespace Hamster {
    inline Expect<PageManager::PageData *> PageManager::try_get_page_data(
        PageDataDescriptor &page, PageMetadata *&metadata) {

        static PageData zero_page = {};

        if (page.get_perms() == (Permissions::WRITE | Permissions::EXECUTE)) {
            // WX is the invalid state
            return Error::FAULT;
        }


        // Check for root page above all
        if (page.page_data_id < 16) {
            PageDataMetadataPage *root_page = &root_metadata_pages[page.page_data_id];

            return reinterpret_cast<PageData *>(root_page);
        }

        if (!try_ensure_paged_in(page, metadata).is_ok()) {
            return error;
        }

        assert(!metadata->paged_in.is_swapped);

        const uint16_t page_slot_id = metadata->paged_in.data_slot_index;


        // note that the write check above will split any
        // zero pages for writing operation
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

    inline void PageManager::unpin_page_metadata(PageDataDescriptor page) {
    }
}


// Layer 6
namespace Hamster {
    inline Expect<PageManager::PageMetadata *> PageManager::try_get_or_alloc_page_metadata(uint32_t page_data_id) {
    }
}

// Layer 7
namespace Hamster {
    inline Expect<PageDataDescriptor> PageManager::try_alloc_zero_page(Permissions perms, bool is_cow, uint8_t backing_store_id, uint32_t backing_store_location) {
    }
}

// Layer 8
namespace Hamster {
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
}



// Layer 9
namespace Hamster {
    inline Expect<PageManager::PageData *> PageManager::try_get_page_data_write(PageDataDescriptor &page, PageMetadata &metadata) {
    }
}

// Layer 10 (Public API)
namespace Hamster {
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

    inline Expect<PageDataDescriptor> PageManager::try_alloc_page(Permissions perms, bool is_shared, uint8_t backing_store_id, uint32_t backing_store_target) {
    }

    inline Expect<PageDataDescriptor> PageManager::try_copy_page(PageDataDescriptor page) {
    }

    inline Expect<> PageManager::try_free_page(PageDataDescriptor &page) {
    }
}
