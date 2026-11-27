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

        struct Page {
            Permissions perms;
            uint16_t handle_refcount;
            bool pinned;
            bool zero;
            /* Swapper *swapper; */

            uint8_t *data;
        };

        using PageID = uint32_t;
        using PageData = uint8_t[PAGE_SIZE];

    public:
        /**
         * @param data_block A region of memory that the PageManager will use to store pages in memory
         * @param data_size How big said region is
         * @param page_table_block Another region of memory the PageManager will use to store its page
         *      table
         * @param page_table_size How big the page table block is
         */
        PageManager(void *data_block, size_t data_size, void *page_table_block, size_t page_table_size);

        class PageHandle {
        public:
            ~PageHandle();

            /**
             * Copy constructs a new page handle, pointing to the
             * same page
             *
             * @param other the other page handle
             */
            PageHandle(const PageHandle &other);
            PageHandle &operator=(const PageHandle &other);

            /**
             * Moves some other page handle into this one. This will leave
             * the other handle in a state only valid for destruction.
             *
             * @param other the other page handle
             */
            PageHandle(PageHandle &&other);
            PageHandle &operator=(PageHandle &&other);

            Permissions get_perms();


            // Don't think we should have a full blown Pointer
            // for the page data, so just read into some buffers
            // instead...

            /**
             * Read some bytes off the page
             *
             * Undefined if `offset + n_bytes > PAGE_SIZE`
             *
             * @param offset The offset in the page to read from
             * @param buf The buffer to read into
             * @param n_bytes The number of bytes to read
             */
            Expect<> read(size_t offset, void *buf, size_t n_bytes);

            /**
             *
             * @param offset The offset in the page to write to
             * @param buf The buffer with the data to write
             * @param n_bytes The number of bytes to write
             */
            Expect<> write(size_t offset, const void *buf, size_t n_bytes);

        private:
            friend class PageManager;

            explicit PageHandle(PageManager *manager, PageID id);

            PageManager *page_manager;
            PageID page;
        };

        /**
         * Allocate a new page from the PageManager
         *
         * @param perms The initial permission of the page
         * @return A handle to the new page. This handle is valid as long as
         *  the PageManager is alive, and the page will be destroyed when
         *  the last handle is destroyed.
         */
        PageHandle alloc_page(Permissions perms = Permissions::READ /* Swapper *swapper */);


    private:
        // A forward linked list of free pages
        Page *page_table;
        size_t page_table_size;
        Page *first_free_page;

        // Also a forward linked list of the page data blocks
        PageData *page_data;
        size_t page_data_size;
        PageData *first_free_page_data;

        Expect<PageID> alloc_page_id();
        void free_page_id(PageID id);

        Expect<PageData *> alloc_page_data();
        void free_page_data(PageData *data);
    };
} // Hamster

