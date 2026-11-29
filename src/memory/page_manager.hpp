//
// Created by tin on 2026-11-23.
//

#pragma once

#include "constants.hpp"
#include "misc/error.hpp"
#include "misc/permissions.hpp"
#include "misc/types.hpp"

namespace Hamster {
    class PageManager {
        // same reason, for the forward linked list
        struct alignas(void *) PageData {
            uint8_t data[PAGE_SIZE];
        };

        // align as a pointer so we can make it a forward linked
        // list of free page slots
        struct alignas(void *) Page {
            PageData *data;
            /* Swapper *swapper; */
            uint16_t refcount;
            Permissions perms;
        };


    public:
        /**
         * Page IDs identify pages
         *
         * Page ID `0` is guaranteed a read-only zero page,
         * with immutable permissions, and is unfreeable.
         */
        using PageID = uint32_t;

        static constexpr size_t DataBlockAlignment = alignof(PageData);
        static constexpr size_t PageTableAlignment = alignof(Page);

        /**
         * Construct a page manager, with some pre allocated buffers
         *
         * These buffers must be aligned to the alignments above.
         *
         * @param data_block A region of memory that the PageManager will use to store pages in memory
         * @param data_size How big said region is
         * @param page_table_block Another region of memory the PageManager will use to store its page
         *      table
         * @param page_table_size How big the page table block is
         */
        PageManager(void *data_block, size_t data_size, void *page_table_block, size_t page_table_size);

        PageManager(const PageManager &) = delete;
        PageManager &operator=(const PageManager &) = delete;


        /**
         * Get a page's permissions
         *
         * @return the permissions
         */
        [[nodiscard]] Permissions get_perms(PageID page_id) const;

        /**
         * @param page_id the page to set
         * @param perms the new permissions
         */
        Expect<> set_perms(PageID page_id, Permissions perms) const;

        /**
         * Read some bytes off the page
         *
         * Undefined if `offset + n_bytes > PAGE_SIZE`
         *
         * @param page_id the page
         * @param offset The offset in the page to read from
         * @param buf The buffer to read into
         * @param n_bytes The number of bytes to read
         */
        Expect<> read(PageID page_id, size_t offset, void *buf, size_t n_bytes) const;

        /**
         * Write to the page
         *
         * Note this may be a little expensive, e.g. CoWing a page
         *
         * Undefined if `offset + n_bytes > PAGE_SIZE`
         *
         * @param page_id
         * @param offset The offset in the page to write to
         * @param buf The buffer with the data to write
         * @param n_bytes The number of bytes to write
         */
        Expect<> write(PageID page_id, size_t offset, const void *buf, size_t n_bytes) const;

        /**
         * Check whether there is at least one free page.
         */
        [[nodiscard]] bool can_alloc_page() const;

        /**
         * Allocate a new page from the PageManager
         *
         * UB if there are no pages to allocate. Check with `can_alloc_page`
         *
         * Note this is just deep copying the zero page.
         *
         * @param perms The initial permission of the page
         * @return the page id
         */
        Expect<PageID> alloc_page(Permissions perms = Permissions::RW);

        /**
         * Shallow reference a new page. This will make a
         * new page that points to the same data, for uses
         * like CoW.
         *
         * Any modifications to the returned page may or
         * may not affect other users, i.e. the returned
         * page may or may not be the same page
         *
         * Note this only attempts to bump a refcount, if
         * the refcount is full, then it will do a deep
         * copy
         *
         * @param page_id The page to clone
         * @return The new page
         */
        Expect<PageID> reference_page(PageID page_id);


        /**
         * Check the amount of references to a given page
         *
         * Use this alongside `reference_page` to implement
         * CoW, and duplicate the page when this returns
         * >1 with `copy_page`.
         *
         * @param page_id The page to check
         * @return The amount of references to this page
         */
        [[nodiscard]] size_t get_num_refs(PageID page_id) const;

        /**
         * Deep copy a page and all its data
         *
         * @param page_id The page to copy
         * @return The copied page ID
         */
        Expect<PageID> copy_page(PageID page_id);

        /**
         * Clean up a page
         *
         * This will also delete any data if needed.
         */
        void free_page(PageID page_id);


    private:
        // A forward linked list of free pages
        Page *page_table;
        size_t page_table_size;
        Page *first_free_page;

        // Also a forward linked list of the page data blocks
        PageData *page_data;
        size_t page_data_size;
        PageData *first_free_page_data;

        Expect<PageData *> alloc_page_data();
        void free_page_data(PageData *data);

        void init_page_table();
        void init_page_data();
    };
} // Hamster

