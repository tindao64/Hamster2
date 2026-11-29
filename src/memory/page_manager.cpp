//
// Created by tin on 2026-11-28.
//

#include <cassert>
#include "page_manager.hpp"

#include <utility>
#include <cstring>

namespace Hamster {
    // forward linked list allocator helpers
    namespace {
        template <typename T>
        Expect<T *> pop_forward_linked_list(T *data_block, size_t data_size, T *&first_free) {
            if (first_free == nullptr) {
                return Error::NOMEM;
            }

            assert(first_free >= data_block && first_free < data_block + data_size);

            T *obj = first_free;

            first_free = *reinterpret_cast<T **>(obj);
            assert(first_free == nullptr || (first_free >= data_block && first_free < data_block + data_size));

            return obj;
        }

        template <typename T>
        void push_forward_linked_list(T *data_block, size_t data_size, T *&first_free, T *obj) {
            assert(first_free == nullptr || (first_free >= data_block && first_free < data_block + data_size));
            assert(obj >= data_block && obj < data_block + data_size);

            *reinterpret_cast<T **>(obj) = first_free;
            first_free = obj;
        }

        template <typename T>
        requires(sizeof(T) >= sizeof(void *))
        void init_forward_linked_list(T *data_block, size_t num_slots) {
            assert(data_block);
            assert(num_slots > 0);

            // point every page to the next one
            for (size_t index = 0; index < num_slots - 1; ++index) {
                *reinterpret_cast<T **>(&data_block[index]) = &data_block[index + 1];
            }

            // point last one nowhere
            *reinterpret_cast<T **>(&data_block[num_slots - 1]) = nullptr;
        }
    }

    PageManager::PageManager(void *data_block, const size_t data_size, void *page_table_block, const size_t page_table_size)
        // these will be set by init_*()
        : first_free_page(nullptr), first_free_page_data(nullptr) {
        assert(reinterpret_cast<std::uintptr_t>(data_block) % DataBlockAlignment == 0);
        assert(reinterpret_cast<std::uintptr_t>(page_table_block) % PageTableAlignment == 0);

        this->page_table = static_cast<Page *>(page_table_block);
        this->page_table_size = page_table_size / sizeof(Page);

        this->page_data = static_cast<PageData *>(data_block);
        this->page_data_size = data_size / PAGE_SIZE;

        init_page_data();
        init_page_table();
    }

    Permissions PageManager::get_perms(const PageID page_id) const {
        assert(page_id < page_table_size);
        return page_table[page_id].perms;
    }

    Expect<> PageManager::set_perms(const PageID page_id, const Permissions perms) const {
        assert(page_id < page_table_size);

        if (page_id == 0 && perms != Permissions::READ) {
            // attempt to change zero page's perms
            return Error::ACCES;
        }

        page_table[page_id].perms = perms;
        return {};
    }

    Expect<> PageManager::read(const PageID page_id, const size_t offset, void *buf, const size_t n_bytes) const {
        assert(page_id < page_table_size);

        const Page &page = page_table[page_id];

        if (!page.perms.check(Permissions::READ)) {
            return Error::FAULT;
        }

        memcpy(buf, page.data->data + offset, n_bytes);

        return {};
    }

    Expect<> PageManager::write(const PageID page_id, const size_t offset, const void *buf, const size_t n_bytes) const {
        assert(page_id < page_table_size);

        const Page &page = page_table[page_id];

        if (!page.perms.check(Permissions::WRITE)) {
            return Error::FAULT;
        }

        memcpy(page.data->data + offset, buf, n_bytes);

        return {};
    }

    bool PageManager::can_alloc_page() const {
        return first_free_page != nullptr;
    }

    Expect<PageManager::PageID> PageManager::alloc_page(const Permissions perms) {
        Expect<PageID> res = copy_page(0);
        if (!res.is_ok()) {
            goto err;
        }

        if (!set_perms(res, perms).is_ok()) {
            goto cleanup_page;
        }

        return res;

    cleanup_page:
        free_page(res);

    err:
        return error;
    }

    Expect<PageManager::PageID> PageManager::reference_page(const PageID page_id) {
        constexpr size_t max_references = static_cast<decltype(Page::refcount)>(-1);

        assert(page_id < page_table_size);

        Page &page = page_table[page_id];

        if (page.refcount >= max_references) {
            // too many references to this, deep copy
            return copy_page(page_id);
        }

        ++page.refcount;

        return page_id;
    }

    size_t PageManager::get_num_refs(const PageID page_id) const {
        assert(page_id < page_table_size);

        const Page &page = page_table[page_id];

        return page.refcount;
    }

    Expect<PageManager::PageID> PageManager::copy_page(const PageID page_id) {
        assert(page_id < page_table_size);

        const Page &old_page = page_table[page_id];

        Expect<Page *> new_page = pop_forward_linked_list(page_table, page_table_size, first_free_page);
        Expect<PageData *> new_page_data;

        if (!new_page.is_ok()) {
            goto err;
        }

        new_page_data = alloc_page_data();
        if (!new_page_data.is_ok()) {
            goto cleanup_page;
        }

        *new_page = {
            .data = new_page_data,
            .refcount = 1,
            .perms = old_page.perms
        };

        memcpy(new_page->data->data, old_page.data->data, PAGE_SIZE);

        return new_page - page_table;

    cleanup_page:
        push_forward_linked_list(page_table, page_table_size, first_free_page, static_cast<Page *>(new_page));
    err:
        return error;
    }

    void PageManager::free_page(const PageID page_id) {
        assert(page_id < page_table_size);

        Page &page = page_table[page_id];

        if (--page.refcount > 0) {
            // still has references somewhere...
            return;
        }

        if (page.data != nullptr) {
            free_page_data(page.data);
        }

        push_forward_linked_list(page_table, page_table_size, first_free_page, &page);
    }

    Expect<PageManager::PageData *> PageManager::alloc_page_data() {
        return pop_forward_linked_list(page_data, page_data_size, first_free_page_data);
    }

    void PageManager::free_page_data(PageData *data) {
        push_forward_linked_list(page_data, page_data_size, first_free_page_data, data);
    }

    void PageManager::init_page_table() {
        init_forward_linked_list(page_table, page_table_size);
        first_free_page = page_table;
    }

    void PageManager::init_page_data() {
        init_forward_linked_list(page_data, page_data_size);
        first_free_page_data = page_data;
    }
}
