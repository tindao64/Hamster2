//
// Created by Claude on 2026-12-18.
// (tweaked by tin)
//


#include <unity.h>
#include "main.hpp"
#include "memory/page_manager.hpp"
#include "port.hpp"


using namespace Hamster;


namespace {
    constexpr Size PAGE_BYTES = static_cast<Size>(PAGE_SIZE);

    // The most live data any single big test holds at once
    constexpr Size MAX_TOTAL_BYTES = 16 * 1024 * 1024;
    constexpr Size MAX_PAGES = MAX_TOTAL_BYTES / PAGE_BYTES;

    // Slots the big tests leave free for metadata / CoW bookkeeping
    constexpr Size SLOT_HEADROOM = 64;
}


// ============================================================================
// CONFIGURATION: change how the page manager is obtained here.
// Everything below only calls pm() and reset_page_manager().
// ============================================================================
namespace {
    alignas(PageManager) Byte pm_storage[sizeof(PageManager)];
    PageManager *pm_instance = nullptr;

    Size num_slots;

    /// Destroy any existing page manager and build a fresh one.
    void reset_page_manager() {
        if (pm_instance) {
            pm_instance->~PageManager();
            pm_instance = nullptr;
        }

        const auto &[_, slot_pool, metadata_block] = default_page_manager_config;
        num_slots = default_page_manager_config.num_slots;

        pm_instance = new(pm_storage) PageManager(num_slots, slot_pool, metadata_block);
    }

    /// The page manager under test.
    PageManager &pm() {
        return *pm_instance;
    }
}
// ============================================================================
namespace {
    // NOTE: no backing stores anywhere in here, they aren't implemented yet.
    // Only anonymous (zero) pages are used, so all data has to fit in RAM at once.

    Byte wbuf[PAGE_BYTES]; // scratch: data to write
    Byte rbuf[PAGE_BYTES]; // scratch: read-back
    Byte pbuf[PAGE_BYTES]; // scratch: expected contents

    /**
     * EAGAIN means "would block". There is no non-blocking mode yet, so the
     * only thing we can do is call again until it goes through. Any other
     * result (success or a real error) is returned as-is, with `error` set.
     */
    template<typename F>
    auto retry(F &&f) {
        auto res = f();
        while (!res.is_ok() && error == Error::AGAIN) {
            res = f();
        }
        return res;
    }

    // --- Deterministic data ----------------------------------------------

    /// Simple sequential-ish pattern, for small tests
    void fill_seq(Byte *buf, Size size, uint8_t seed) {
        for (Size i = 0; i < size; ++i) {
            buf[i] = static_cast<Byte>((seed + i * 7) & 0xFF);
        }
    }

    /// Byte `i` of page number `page`, for a given seed. Different for every page and seed.
    Byte pattern_byte(uint32_t page, uint32_t seed, Size i) {
        uint32_t x = (page + 1) * 2654435761u ^ (seed * 40503u) ^ (static_cast<uint32_t>(i) * 2246822519u);
        x ^= x >> 15;
        x *= 2654435761u;
        x ^= x >> 13;
        return static_cast<Byte>(x & 0xFF);
    }

    void fill_page_pattern(Byte *buf, uint32_t page, uint32_t seed) {
        for (Size i = 0; i < PAGE_BYTES; ++i) {
            buf[i] = pattern_byte(page, seed, i);
        }
    }

    // --- Helpers that assert success -------------------------------------

    PageDataDescriptor alloc_zero(Permissions perms = Permissions::RW, bool is_cow = true) {
        auto res = retry([&] { return pm().try_alloc_zero_page(perms, is_cow); });
        TEST_ASSERT_TRUE_MESSAGE(res.is_ok(), "alloc zero page failed");
        return static_cast<PageDataDescriptor>(res);
    }

    PageDataDescriptor copy_page(PageDataDescriptor &page) {
        auto res = retry([&] { return pm().try_copy_page(page); });
        TEST_ASSERT_TRUE_MESSAGE(res.is_ok(), "copy page failed");
        return static_cast<PageDataDescriptor>(res);
    }

    void write_ok(PageDataDescriptor &page, Offset off, const void *buf, Size size) {
        auto res = retry([&] { return pm().try_write(page, off, buf, size); });
        TEST_ASSERT_TRUE_MESSAGE(res.is_ok(), "write failed");
    }

    void read_ok(PageDataDescriptor page, Offset off, void *buf, Size size) {
        auto res = retry([&] { return pm().try_read(page, off, buf, size); });
        TEST_ASSERT_TRUE_MESSAGE(res.is_ok(), "read failed");
    }

    void free_ok(PageDataDescriptor &page) {
        auto res = retry([&] { return pm().try_free_page(page); });
        TEST_ASSERT_TRUE_MESSAGE(res.is_ok(), "free failed");
    }

    /// On a content mismatch, fail showing the page index (+1) as the "Actual" value
    void fail_page(Size page_idx) {
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, static_cast<uint32_t>(page_idx + 1),
                                         "page content mismatch; Actual = failing page index + 1");
    }

    /// Compare a whole page against the buffer `expected`
    void check_page(PageDataDescriptor page, Size page_idx, const Byte *expected) {
        memset(rbuf, 0xAA, PAGE_BYTES);
        read_ok(page, 0, rbuf, PAGE_BYTES);

        if (memcmp(expected, rbuf, PAGE_BYTES) != 0) {
            fail_page(page_idx);
        }
    }

    void assert_page_equals(PageDataDescriptor page, const Byte *expected) {
        check_page(page, 0, expected);
    }

    void assert_page_zero(PageDataDescriptor page) {
        static Byte zeros[PAGE_BYTES];
        memset(zeros, 0, PAGE_BYTES);
        check_page(page, 0, zeros);
    }

    // ========================================================================
    // Basic allocation / read / write
    // ========================================================================

    void test_default_descriptor_is_invalid() {
        PageDataDescriptor d;
        TEST_ASSERT_TRUE(d == PageDataDescriptor::INVALID);
    }

    void test_zero_page_reads_zero() {
        auto page = alloc_zero();
        assert_page_zero(page);
    }

    void test_zero_page_perms() {
        auto rw = alloc_zero(Permissions::RW);
        TEST_ASSERT_TRUE(rw.get_perms() == Permissions::RW);

        auto ro = alloc_zero(Permissions::READ);
        TEST_ASSERT_TRUE(ro.get_perms() == Permissions::READ);
    }

    void test_write_then_read_full_page() {
        auto page = alloc_zero();

        fill_seq(wbuf, PAGE_BYTES, 1);
        write_ok(page, 0, wbuf, PAGE_BYTES);

        assert_page_equals(page, wbuf);
    }

    void test_write_then_read_partial() {
        auto page = alloc_zero();

        constexpr Offset off = 100;
        constexpr Size len = 50;

        fill_seq(wbuf, len, 9);
        write_ok(page, off, wbuf, len);

        memset(rbuf, 0, len);
        read_ok(page, off, rbuf, len);
        TEST_ASSERT_EQUAL_MEMORY(wbuf, rbuf, len);
    }

    void test_partial_write_does_not_clobber_neighbors() {
        auto page = alloc_zero();

        constexpr Offset off = 64;
        constexpr Size len = 16;

        fill_seq(wbuf, len, 3);
        write_ok(page, off, wbuf, len);

        // Everything before and after the written region must still be zero
        memset(rbuf, 0xAA, PAGE_BYTES);
        read_ok(page, 0, rbuf, PAGE_BYTES);

        for (Size i = 0; i < PAGE_BYTES; ++i) {
            if (i >= off && i < off + len) {
                TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(wbuf[i - off]), static_cast<uint8_t>(rbuf[i]));
            } else {
                TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(rbuf[i]));
            }
        }
    }

    void test_overwrite() {
        auto page = alloc_zero();

        fill_seq(wbuf, PAGE_BYTES, 1);
        write_ok(page, 0, wbuf, PAGE_BYTES);

        fill_seq(wbuf, PAGE_BYTES, 2);
        write_ok(page, 0, wbuf, PAGE_BYTES);

        assert_page_equals(page, wbuf);
    }

    void test_independent_pages() {
        auto a = alloc_zero();
        auto b = alloc_zero();
        auto c = alloc_zero();

        static Byte pa[PAGE_BYTES], pb[PAGE_BYTES], pc[PAGE_BYTES];
        fill_seq(pa, PAGE_BYTES, 10);
        fill_seq(pb, PAGE_BYTES, 20);
        fill_seq(pc, PAGE_BYTES, 30);

        write_ok(a, 0, pa, PAGE_BYTES);
        write_ok(b, 0, pb, PAGE_BYTES);
        write_ok(c, 0, pc, PAGE_BYTES);

        assert_page_equals(a, pa);
        assert_page_equals(b, pb);
        assert_page_equals(c, pc);
    }

    // ========================================================================
    // Permissions
    // ========================================================================

    void test_read_only_page_rejects_write() {
        auto page = alloc_zero(Permissions::READ);

        fill_seq(wbuf, 8, 1);
        auto res = retry([&] { return pm().try_write(page, 0, wbuf, 8); });

        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::ACCES, error);

        // And it must not have been modified
        assert_page_zero(page);
    }

    void test_write_only_page_rejects_read() {
        auto page = alloc_zero(Permissions::WRITE);

        auto res = retry([&] { return pm().try_read(page, 0, rbuf, 8); });

        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::ACCES, error);
    }

    void test_write_only_page_accepts_write() {
        auto page = alloc_zero(Permissions::WRITE);

        fill_seq(wbuf, 8, 1);
        write_ok(page, 0, wbuf, 8);
    }

    void test_set_perms_takes_effect() {
        auto page = alloc_zero(Permissions::RW);

        fill_seq(wbuf, 8, 4);
        write_ok(page, 0, wbuf, 8);

        page.set_perms(Permissions::READ);
        TEST_ASSERT_TRUE(page.get_perms() == Permissions::READ);

        auto res = retry([&] { return pm().try_write(page, 0, wbuf, 8); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::ACCES, error);

        // Reading still works and sees the earlier write
        memset(rbuf, 0, 8);
        read_ok(page, 0, rbuf, 8);
        TEST_ASSERT_EQUAL_MEMORY(wbuf, rbuf, 8);

        // Re-enable writing
        page.set_perms(Permissions::RW);
        write_ok(page, 0, wbuf, 8);
    }

    // ========================================================================
    // Copy: CoW
    // ========================================================================

    void test_cow_copy_sees_original_data() {
        auto orig = alloc_zero(Permissions::RW, true);

        fill_seq(wbuf, PAGE_BYTES, 5);
        write_ok(orig, 0, wbuf, PAGE_BYTES);

        auto copy = copy_page(orig);

        assert_page_equals(copy, wbuf);
        assert_page_equals(orig, wbuf);
    }

    void test_cow_write_to_copy_leaves_original() {
        auto orig = alloc_zero(Permissions::RW, true);

        static Byte before[PAGE_BYTES], after[PAGE_BYTES];
        fill_seq(before, PAGE_BYTES, 5);
        fill_seq(after, PAGE_BYTES, 6);

        write_ok(orig, 0, before, PAGE_BYTES);

        auto copy = copy_page(orig);
        write_ok(copy, 0, after, PAGE_BYTES);

        assert_page_equals(orig, before);
        assert_page_equals(copy, after);
    }

    void test_cow_write_to_original_leaves_copy() {
        auto orig = alloc_zero(Permissions::RW, true);

        static Byte before[PAGE_BYTES], after[PAGE_BYTES];
        fill_seq(before, PAGE_BYTES, 5);
        fill_seq(after, PAGE_BYTES, 6);

        write_ok(orig, 0, before, PAGE_BYTES);

        auto copy = copy_page(orig);
        write_ok(orig, 0, after, PAGE_BYTES);

        assert_page_equals(copy, before);
        assert_page_equals(orig, after);
    }

    void test_cow_write_changes_descriptor() {
        auto orig = alloc_zero(Permissions::RW, true);
        fill_seq(wbuf, 8, 1);
        write_ok(orig, 0, wbuf, 8);

        auto copy = copy_page(orig);
        auto copy_before_write = copy;

        // try_write may rewrite the descriptor when it hits a CoW fault
        fill_seq(wbuf, 8, 2);
        write_ok(copy, 0, wbuf, 8);

        TEST_ASSERT_FALSE(copy == copy_before_write);
    }

    void test_cow_copy_of_copy() {
        auto a = alloc_zero(Permissions::RW, true);

        static Byte p1[PAGE_BYTES], p2[PAGE_BYTES];
        fill_seq(p1, PAGE_BYTES, 1);
        fill_seq(p2, PAGE_BYTES, 2);
        write_ok(a, 0, p1, PAGE_BYTES);

        auto b = copy_page(a);
        auto c = copy_page(b);

        write_ok(b, 0, p2, PAGE_BYTES);

        assert_page_equals(a, p1);
        assert_page_equals(b, p2);
        assert_page_equals(c, p1);
    }

    // ========================================================================
    // Copy: shared
    // ========================================================================

    void test_shared_copy_sees_writes() {
        auto orig = alloc_zero(Permissions::RW, false);
        auto copy = copy_page(orig);

        fill_seq(wbuf, PAGE_BYTES, 7);
        write_ok(copy, 0, wbuf, PAGE_BYTES);

        assert_page_equals(orig, wbuf);
        assert_page_equals(copy, wbuf);

        fill_seq(wbuf, PAGE_BYTES, 8);
        write_ok(orig, 0, wbuf, PAGE_BYTES);

        assert_page_equals(orig, wbuf);
        assert_page_equals(copy, wbuf);
    }

    // ========================================================================
    // Freeing
    // ========================================================================

    void test_free_page() {
        auto page = alloc_zero();

        fill_seq(wbuf, 8, 1);
        write_ok(page, 0, wbuf, 8);

        free_ok(page);
    }

    void test_free_original_keeps_copy_alive() {
        auto orig = alloc_zero(Permissions::RW, true);

        fill_seq(wbuf, PAGE_BYTES, 11);
        write_ok(orig, 0, wbuf, PAGE_BYTES);

        auto copy = copy_page(orig);
        free_ok(orig);

        assert_page_equals(copy, wbuf);
    }

    void test_free_copy_keeps_original_alive() {
        auto orig = alloc_zero(Permissions::RW, true);

        fill_seq(wbuf, PAGE_BYTES, 12);
        write_ok(orig, 0, wbuf, PAGE_BYTES);

        auto copy = copy_page(orig);
        free_ok(copy);

        assert_page_equals(orig, wbuf);
    }

    void test_free_shared_copy_keeps_other_alive() {
        auto orig = alloc_zero(Permissions::RW, false);
        auto copy = copy_page(orig);

        fill_seq(wbuf, PAGE_BYTES, 13);
        write_ok(orig, 0, wbuf, PAGE_BYTES);

        free_ok(orig);
        assert_page_equals(copy, wbuf);
    }

    void test_alloc_free_cycles_do_not_leak() {
        // Far more cycles than there are slots: a leak would run us out
        for (Size i = 0; i < 4 * num_slots; ++i) {
            auto page = alloc_zero();

            fill_seq(wbuf, 32, static_cast<uint8_t>(i));
            write_ok(page, 0, wbuf, 32);

            free_ok(page);
        }
    }

    void test_copy_free_cycles_do_not_leak() {
        auto orig = alloc_zero(Permissions::RW, true);

        fill_seq(wbuf, PAGE_BYTES, 14);
        write_ok(orig, 0, wbuf, PAGE_BYTES);

        for (Size i = 0; i < 4 * num_slots; ++i) {
            auto copy = copy_page(orig);

            // Force the CoW break so a real page gets allocated, then free it
            write_ok(copy, 0, wbuf, 1);
            free_ok(copy);
        }

        assert_page_equals(orig, wbuf);
    }

    void test_recycled_page_is_zeroed() {
        {
            auto page = alloc_zero();
            fill_seq(wbuf, PAGE_BYTES, 0xFF);
            write_ok(page, 0, wbuf, PAGE_BYTES);
            free_ok(page);
        }

        // New zero pages must not leak data from freed ones
        for (int i = 0; i < 4; ++i) {
            auto page = alloc_zero();
            assert_page_zero(page);
        }
    }

    // ========================================================================
    // Invalid descriptor
    // ========================================================================

    void test_invalid_descriptor_write_faults() {
        PageDataDescriptor bad = PageDataDescriptor::INVALID;

        fill_seq(wbuf, 8, 1);
        auto res = retry([&] { return pm().try_write(bad, 0, wbuf, 8); });

        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::FAULT, error);
    }

    void test_default_descriptor_write_faults() {
        PageDataDescriptor bad; // default constructs as INVALID

        fill_seq(wbuf, 8, 1);
        auto res = retry([&] { return pm().try_write(bad, 0, wbuf, 8); });

        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::FAULT, error);
    }

    void test_invalid_descriptor_read_fails() {
        // INVALID has no read permission, so this may be reported as EFAULT or EACCES
        auto res = retry([&] { return pm().try_read(PageDataDescriptor::INVALID, 0, rbuf, 8); });

        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_TRUE(error == Error::FAULT || error == Error::ACCES);
    }

    void test_invalid_descriptor_copy_fails() {
        PageDataDescriptor bad;
        auto res = retry([&] { return pm().try_copy_page(bad); });

        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_TRUE(error == Error::FAULT || error == Error::ACCES);
    }

    // ========================================================================
    // Big data (up to 16MiB live at once)
    // ========================================================================

    /// Fixed-capacity list of descriptors (static storage, so big tests don't use the stack)
    class PageVec {
    public:
        void clear() {
            count = 0;
        }

        Size size() const {
            return count;
        }

        void push(const PageDataDescriptor &d) {
            TEST_ASSERT_TRUE_MESSAGE(count < MAX_PAGES, "PageVec full");
            items[count++] = d;
        }

        PageDataDescriptor &operator[](Size i) {
            return items[i];
        }

    private:
        PageDataDescriptor items[MAX_PAGES];
        Size count = 0;
    };

    PageVec vec_a;
    PageVec vec_b;

    /// How many pages the big tests use: 16MiB, or whatever fits in num_slots
    Size big_pages() {
        const Size avail = num_slots > SLOT_HEADROOM ? num_slots - SLOT_HEADROOM : 0;
        const Size n = avail < MAX_PAGES ? avail : MAX_PAGES;

        TEST_ASSERT_TRUE_MESSAGE(n >= 8, "num_slots too small for the big tests");
        return n;
    }

    Size gcd(Size a, Size b) {
        while (b) {
            Size t = a % b;
            a = b;
            b = t;
        }
        return a;
    }

    /// The k-th page visited out of n, using a stride coprime with n.
    /// Visits every page exactly once, in a scattered order.
    Size scattered(Size k, Size n) {
        static Size stride = 0;
        static Size stride_n = 0;

        if (stride_n != n) {
            stride = 7919 % n;
            while (stride == 0 || gcd(stride, n) != 1) {
                ++stride;
            }
            stride_n = n;
        }

        return (k * stride) % n;
    }

    // --- Bulk operations -------------------------------------------------

    /// Allocate `count` zero pages into `v`
    void alloc_many(PageVec &v, Size count, bool is_cow = true) {
        v.clear();
        for (Size i = 0; i < count; ++i) {
            v.push(alloc_zero(Permissions::RW, is_cow));
        }
    }

    void write_pattern(PageVec &v, Size idx, uint32_t seed) {
        fill_page_pattern(pbuf, static_cast<uint32_t>(idx), seed);
        write_ok(v[idx], 0, pbuf, PAGE_BYTES);
    }

    void verify_pattern(PageVec &v, Size idx, uint32_t seed) {
        fill_page_pattern(pbuf, static_cast<uint32_t>(idx), seed);
        check_page(v[idx], idx, pbuf);
    }

    void verify_zero(PageVec &v, Size idx) {
        memset(pbuf, 0, PAGE_BYTES);
        check_page(v[idx], idx, pbuf);
    }

    void write_all(PageVec &v, uint32_t seed) {
        for (Size i = 0; i < v.size(); ++i) {
            write_pattern(v, i, seed);
        }
    }

    void verify_all(PageVec &v, uint32_t seed) {
        for (Size i = 0; i < v.size(); ++i) {
            verify_pattern(v, i, seed);
        }
    }

    void free_all(PageVec &v) {
        for (Size i = 0; i < v.size(); ++i) {
            free_ok(v[i]);
        }
        v.clear();
    }

    /// Copy every page of `src` into `dst`, in order
    void copy_all(PageVec &src, PageVec &dst) {
        dst.clear();
        for (Size i = 0; i < src.size(); ++i) {
            dst.push(copy_page(src[i]));
        }
    }

    // --- 16MiB of independent pages --------------------------------------

    void test_16mib_reads_zero() {
        alloc_many(vec_a, big_pages());

        for (Size i = 0; i < vec_a.size(); ++i) {
            verify_zero(vec_a, i);
        }
    }

    void test_16mib_write_sequential_verify_sequential() {
        alloc_many(vec_a, big_pages());

        write_all(vec_a, 1);
        verify_all(vec_a, 1);
    }

    void test_16mib_write_sequential_verify_reverse() {
        alloc_many(vec_a, big_pages());
        write_all(vec_a, 1);

        for (Size i = vec_a.size(); i-- > 0;) {
            verify_pattern(vec_a, i, 1);
        }
    }

    void test_16mib_write_scattered_verify_sequential() {
        alloc_many(vec_a, big_pages());

        for (Size k = 0; k < vec_a.size(); ++k) {
            write_pattern(vec_a, scattered(k, vec_a.size()), 2);
        }

        verify_all(vec_a, 2);
    }

    void test_16mib_write_sequential_verify_scattered() {
        alloc_many(vec_a, big_pages());
        write_all(vec_a, 3);

        for (Size k = 0; k < vec_a.size(); ++k) {
            verify_pattern(vec_a, scattered(k, vec_a.size()), 3);
        }
    }

    void test_16mib_overwrite() {
        alloc_many(vec_a, big_pages());

        write_all(vec_a, 1);
        write_all(vec_a, 2);

        verify_all(vec_a, 2);
    }

    void test_16mib_untouched_pages_stay_zero() {
        // Write only the even pages: the odd ones must stay zero
        alloc_many(vec_a, big_pages());

        for (Size i = 0; i < vec_a.size(); i += 2) {
            write_pattern(vec_a, i, 4);
        }

        for (Size i = 0; i < vec_a.size(); ++i) {
            if (i % 2 == 0) {
                verify_pattern(vec_a, i, 4);
            } else {
                verify_zero(vec_a, i);
            }
        }
    }

    void test_16mib_page_boundary_bytes() {
        // Only the first and last byte of each page get written
        alloc_many(vec_a, big_pages());

        for (Size i = 0; i < vec_a.size(); ++i) {
            const Byte first = static_cast<Byte>(0xA5 ^ (i & 0xFF));
            const Byte last = static_cast<Byte>(0x5A ^ ((i >> 8) & 0xFF));

            write_ok(vec_a[i], 0, &first, 1);
            write_ok(vec_a[i], PAGE_BYTES - 1, &last, 1);
        }

        for (Size i = 0; i < vec_a.size(); ++i) {
            memset(pbuf, 0, PAGE_BYTES);
            pbuf[0] = static_cast<Byte>(0xA5 ^ (i & 0xFF));
            pbuf[PAGE_BYTES - 1] = static_cast<Byte>(0x5A ^ ((i >> 8) & 0xFF));

            check_page(vec_a[i], i, pbuf);
        }
    }

    void test_16mib_variable_sized_chunks() {
        // A different (offset, length) chunk in every page, checked against a model
        alloc_many(vec_a, big_pages());

        static Byte chunk[PAGE_BYTES];

        for (Size i = 0; i < vec_a.size(); ++i) {
            const Size off = (i * 37) % PAGE_BYTES;
            const Size len = 1 + (i * 101) % (PAGE_BYTES - off);

            for (Size j = 0; j < len; ++j) {
                chunk[j] = pattern_byte(static_cast<uint32_t>(i), 5, j);
            }

            write_ok(vec_a[i], off, chunk, len);

            // Model: zeros everywhere except the chunk
            memset(pbuf, 0, PAGE_BYTES);
            memcpy(pbuf + off, chunk, len);

            check_page(vec_a[i], i, pbuf);
        }
    }

    // --- Freeing and reuse of big regions --------------------------------

    void test_16mib_free_and_refill() {
        // Free everything and take all 16MiB again, several times over
        for (uint32_t round = 0; round < 3; ++round) {
            alloc_many(vec_a, big_pages());
            write_all(vec_a, 10 + round);
            verify_all(vec_a, 10 + round);
            free_all(vec_a);
        }
    }

    void test_16mib_recycled_pages_are_zeroed() {
        alloc_many(vec_a, big_pages());
        write_all(vec_a, 0xFF);
        free_all(vec_a);

        // Same memory comes back as fresh zero pages: no stale data
        alloc_many(vec_a, big_pages());
        for (Size i = 0; i < vec_a.size(); ++i) {
            verify_zero(vec_a, i);
        }
    }

    void test_16mib_free_in_scattered_order_then_refill() {
        alloc_many(vec_a, big_pages());
        write_all(vec_a, 1);

        for (Size k = 0; k < vec_a.size(); ++k) {
            free_ok(vec_a[scattered(k, vec_a.size())]);
        }

        alloc_many(vec_a, big_pages());
        write_all(vec_a, 2);
        verify_all(vec_a, 2);
    }

    // --- CoW over big regions --------------------------------------------

    /// Half-size original, CoW-copied, then every page of one side is rewritten:
    /// the full 16MiB is live in the end.
    void cow_diverge(bool write_copy_side) {
        alloc_many(vec_a, big_pages() / 2, true);
        write_all(vec_a, 1);

        copy_all(vec_a, vec_b);

        // Copies see the original data
        verify_all(vec_b, 1);

        PageVec &writer = write_copy_side ? vec_b : vec_a;
        PageVec &other = write_copy_side ? vec_a : vec_b;

        write_all(writer, 2);

        verify_all(writer, 2);
        verify_all(other, 1);
    }

    void test_cow_8mib_diverge_write_copy() {
        cow_diverge(true);
    }

    void test_cow_8mib_diverge_write_original() {
        cow_diverge(false);
    }

    void test_cow_copies_do_not_consume_slots() {
        // A CoW copy must not take a slot until it is written to. We can't ask the
        // page manager how many slots are free, but we do know how many exist: make
        // more copies than there are slots. If copying took even one slot each, the
        // manager would run out part way through and a copy would fail.
        const Size n = big_pages();

        alloc_many(vec_a, n, true);
        write_all(vec_a, 1);

        const Size rounds = num_slots / n + 2; // rounds * n > num_slots

        for (Size r = 0; r < rounds; ++r) {
            // Earlier rounds' copies are deliberately dropped without freeing, so they
            // stay alive. reset_page_manager() cleans them up after the test.
            vec_b.clear();

            for (Size i = 0; i < n; ++i) {
                // One call, no retry(): with enough RAM a CoW copy has no reason to block,
                // and out-of-slots shows up as EAGAIN, which we want to fail on, not loop on.
                auto res = pm().try_copy_page(vec_a[i]);
                TEST_ASSERT_TRUE_MESSAGE(res.is_ok(), "copy failed; copies are probably taking slots");
                vec_b.push(static_cast<PageDataDescriptor>(res));
            }
        }

        // The last round's copies and the original all still see the data
        verify_all(vec_b, 1);
        verify_all(vec_a, 1);
    }

    void test_cow_16mib_free_original_keeps_copy() {
        alloc_many(vec_a, big_pages(), true);
        write_all(vec_a, 1);

        copy_all(vec_a, vec_b);
        free_all(vec_a);

        verify_all(vec_b, 1);

        // And the surviving copy is still fully writable
        write_all(vec_b, 2);
        verify_all(vec_b, 2);
    }

    void test_cow_16mib_free_copy_keeps_original() {
        alloc_many(vec_a, big_pages(), true);
        write_all(vec_a, 1);

        copy_all(vec_a, vec_b);
        free_all(vec_b);

        verify_all(vec_a, 1);

        write_all(vec_a, 2);
        verify_all(vec_a, 2);
    }

    void test_cow_partial_divergence() {
        // Copy 16MiB, then write only every 3rd page of the copy
        alloc_many(vec_a, big_pages(), true);
        write_all(vec_a, 1);
        copy_all(vec_a, vec_b);

        for (Size i = 0; i < vec_b.size(); i += 3) {
            write_pattern(vec_b, i, 2);
        }

        for (Size i = 0; i < vec_a.size(); ++i) {
            verify_pattern(vec_a, i, 1);
            verify_pattern(vec_b, i, (i % 3 == 0) ? 2 : 1);
        }
    }

    void test_cow_many_copies_of_one_page() {
        constexpr Size COPIES = 128;
        static_assert(COPIES <= MAX_PAGES);

        alloc_many(vec_a, 1, true);
        write_pattern(vec_a, 0, 1);

        vec_b.clear();
        for (Size k = 0; k < COPIES; ++k) {
            vec_b.push(copy_page(vec_a[0]));
        }

        // Break CoW on every 4th copy, each with its own data
        for (Size k = 0; k < COPIES; k += 4) {
            fill_page_pattern(pbuf, 0, static_cast<uint32_t>(100 + k));
            write_ok(vec_b[k], 0, pbuf, PAGE_BYTES);
        }

        // Everyone has their own view
        verify_pattern(vec_a, 0, 1);
        for (Size k = 0; k < COPIES; ++k) {
            if (k % 4 == 0) {
                fill_page_pattern(pbuf, 0, static_cast<uint32_t>(100 + k));
            } else {
                fill_page_pattern(pbuf, 0, 1);
            }
            check_page(vec_b[k], k, pbuf);
        }

        // Free in reverse order, original last
        for (Size k = COPIES; k-- > 0;) {
            free_ok(vec_b[k]);
        }
        verify_pattern(vec_a, 0, 1);
        free_ok(vec_a[0]);
    }

    // --- Shared pages over big regions -----------------------------------

    void test_shared_8mib_both_views_agree() {
        const Size half = big_pages() / 2;

        alloc_many(vec_a, half, false);
        copy_all(vec_a, vec_b);

        // Even pages are written through the copy, odd pages through the original
        for (Size i = 0; i < half; ++i) {
            if (i % 2 == 0) {
                write_pattern(vec_b, i, 2);
            } else {
                write_pattern(vec_a, i, 3);
            }
        }

        // Both views must see all the writes
        for (Size i = 0; i < half; ++i) {
            const uint32_t seed = (i % 2 == 0) ? 2 : 3;
            verify_pattern(vec_a, i, seed);
            verify_pattern(vec_b, i, seed);
        }
    }

    void test_shared_8mib_free_one_side() {
        alloc_many(vec_a, big_pages() / 2, false);
        copy_all(vec_a, vec_b);

        write_all(vec_a, 1);
        free_all(vec_a);

        verify_all(vec_b, 1);
    }

    // --- Mixed -----------------------------------------------------------

    void test_mixed_cow_shared_and_plain_16mib() {
        // 4MiB plain + 4MiB shared (+ its alias) + 4MiB CoW (+ a fully diverged copy) = 16MiB
        const Size quarter = big_pages() / 4;

        // Plain
        alloc_many(vec_a, quarter, true);
        write_all(vec_a, 1);

        // Shared: write through one handle, read through the alias
        static PageVec shared_pages, shared_alias;
        alloc_many(shared_pages, quarter, false);
        copy_all(shared_pages, shared_alias);
        write_all(shared_pages, 2);

        // CoW, then diverge the copy completely
        static PageVec cow_pages, cow_copy;
        alloc_many(cow_pages, quarter, true);
        write_all(cow_pages, 3);
        copy_all(cow_pages, cow_copy);
        write_all(cow_copy, 4);

        verify_all(vec_a, 1);
        verify_all(shared_pages, 2);
        verify_all(shared_alias, 2);
        verify_all(cow_pages, 3);
        verify_all(cow_copy, 4);
    }

    void test_shared_page_max_references() {
        // Assumes the refcount tops out at 1023 references: the original plus 1022 copies
        constexpr Size MAX_REFS = 1023;
        static_assert(MAX_REFS - 1 <= MAX_PAGES);

        auto orig = alloc_zero(Permissions::RW, false);
        fill_seq(wbuf, PAGE_BYTES, 1);
        write_ok(orig, 0, wbuf, PAGE_BYTES);

        // Fill the refcount
        vec_b.clear();
        for (Size i = 1; i < MAX_REFS; ++i) {
            vec_b.push(copy_page(orig));
        }

        // Full: copying via any handle must now be refused
        auto res = retry([&] { return pm().try_copy_page(orig); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::NOMEM, error);

        res = retry([&] { return pm().try_copy_page(vec_b[0]); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::NOMEM, error);

        // All 1023 handles see the original data
        assert_page_equals(orig, wbuf);
        for (Size i = 0; i < vec_b.size(); ++i) {
            assert_page_equals(vec_b[i], wbuf);
        }

        // A write through one handle is visible through all of them
        fill_seq(wbuf, PAGE_BYTES, 2);
        write_ok(vec_b[500], 0, wbuf, PAGE_BYTES);

        assert_page_equals(orig, wbuf);
        for (Size i = 0; i < vec_b.size(); ++i) {
            assert_page_equals(vec_b[i], wbuf);
        }

        // Freeing one reference makes room for exactly one more
        free_ok(vec_b[0]);
        auto again = copy_page(orig);
        assert_page_equals(again, wbuf);

        res = retry([&] { return pm().try_copy_page(orig); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::NOMEM, error);

        // Free everything
        for (Size i = 1; i < vec_b.size(); ++i) {
            free_ok(vec_b[i]);
        }
        free_ok(again);
        free_ok(orig);
    }

    void test_cow_page_many_references() {
        // Goes well past 1023 references, so it also covers a full refcount. For CoW
        // pages that must keep working: per the docs, only shared pages fail with ENOMEM.
        constexpr Size COPIES = 2048;
        constexpr Size BREAK_EVERY = 16;
        static_assert(COPIES <= MAX_PAGES);

        // If a full refcount makes copies duplicate the data, each one needs a slot
        TEST_ASSERT_TRUE_MESSAGE(num_slots >= COPIES + COPIES / BREAK_EVERY + SLOT_HEADROOM,
                                 "num_slots too small for this test");

        auto orig = alloc_zero(Permissions::RW, true);
        fill_page_pattern(pbuf, 0, 1);
        write_ok(orig, 0, pbuf, PAGE_BYTES);

        // Copies alternate between copying the original and copying the previous copy,
        // so we get both a wide fan-out and long chains of references
        vec_b.clear();
        for (Size i = 0; i < COPIES; ++i) {
            PageDataDescriptor &src = (i % 2 == 0) ? orig : vec_b[i - 1];
            vec_b.push(copy_page(src));
        }

        // Everyone sees the original data
        fill_page_pattern(pbuf, 0, 1);
        check_page(orig, 0, pbuf);
        for (Size i = 0; i < COPIES; ++i) {
            check_page(vec_b[i], i, pbuf);
        }

        // Break CoW on every 16th copy with its own data, and on the original too
        for (Size k = 0; k < COPIES; k += BREAK_EVERY) {
            fill_page_pattern(pbuf, 0, static_cast<uint32_t>(100 + k));
            write_ok(vec_b[k], 0, pbuf, PAGE_BYTES);
        }
        fill_page_pattern(pbuf, 0, 2);
        write_ok(orig, 0, pbuf, PAGE_BYTES);

        // Each handle sees only its own data
        check_page(orig, 0, pbuf);
        for (Size k = 0; k < COPIES; ++k) {
            if (k % BREAK_EVERY == 0) {
                fill_page_pattern(pbuf, 0, static_cast<uint32_t>(100 + k));
            } else {
                fill_page_pattern(pbuf, 0, 1);
            }
            check_page(vec_b[k], k, pbuf);
        }

        // Free odd copies first, then even ones, so the references drop out of order
        for (Size k = 1; k < COPIES; k += 2) {
            free_ok(vec_b[k]);
        }
        for (Size k = 0; k < COPIES; k += 2) {
            free_ok(vec_b[k]);
        }

        // The original is still intact
        fill_page_pattern(pbuf, 0, 2);
        check_page(orig, 0, pbuf);
        free_ok(orig);
    }

    // --- Pin / unshare helpers -------------------------------------------

    /// Pin a page and return a pointer to its PAGE_SIZE bytes. May change `page` (CoW/zero split).
    void *pin_ok(PageDataDescriptor &page, Permissions perms = Permissions::RW) {
        auto res = retry([&] { return pm().try_pin_page(page, perms); });
        TEST_ASSERT_TRUE_MESSAGE(res.is_ok(), "pin failed");

        void *p = static_cast<void *>(res);
        TEST_ASSERT_NOT_NULL_MESSAGE(p, "pin returned null");
        return p;
    }

    void unpin_ok(PageDataDescriptor page) {
        auto res = retry([&] { return pm().try_unpin_page(page); });
        TEST_ASSERT_TRUE_MESSAGE(res.is_ok(), "unpin failed");
    }

    void unshare_ok(PageDataDescriptor &page) {
        auto res = retry([&] { return pm().try_unshare_page(page); });
        TEST_ASSERT_TRUE_MESSAGE(res.is_ok(), "unshare failed");
    }

    /// Write the pattern for (page_idx, seed) through a pinned pointer
    void write_ptr(void *p, Size page_idx, uint32_t seed) {
        fill_page_pattern(pbuf, static_cast<uint32_t>(page_idx), seed);
        memcpy(p, pbuf, PAGE_BYTES);
    }

    /// Check the pinned memory holds the pattern for (page_idx, seed)
    void check_ptr(const void *p, Size page_idx, uint32_t seed) {
        fill_page_pattern(pbuf, static_cast<uint32_t>(page_idx), seed);

        if (memcmp(pbuf, p, PAGE_BYTES) != 0) {
            fail_page(page_idx);
        }
    }

    // ========================================================================
    // Pinning
    // ========================================================================

    void test_pin_zero_page_is_zero() {
        auto page = alloc_zero();

        void *p = pin_ok(page);

        static Byte zeros[PAGE_BYTES];
        memset(zeros, 0, PAGE_BYTES);
        TEST_ASSERT_EQUAL_MEMORY(zeros, p, PAGE_BYTES);

        unpin_ok(page);
    }

    void test_pin_write_visible_to_read() {
        auto page = alloc_zero();

        void *p = pin_ok(page);
        fill_seq(wbuf, PAGE_BYTES, 1);
        memcpy(p, wbuf, PAGE_BYTES);
        unpin_ok(page);

        assert_page_equals(page, wbuf);
    }

    void test_write_visible_through_pin() {
        auto page = alloc_zero();

        fill_seq(wbuf, PAGE_BYTES, 2);
        write_ok(page, 0, wbuf, PAGE_BYTES);

        void *p = pin_ok(page);
        TEST_ASSERT_EQUAL_MEMORY(wbuf, p, PAGE_BYTES);
        unpin_ok(page);
    }

    void test_pin_splits_cow_copy() {
        auto orig = alloc_zero(Permissions::RW, true);

        static Byte before[PAGE_BYTES], after[PAGE_BYTES];
        fill_seq(before, PAGE_BYTES, 3);
        fill_seq(after, PAGE_BYTES, 4);
        write_ok(orig, 0, before, PAGE_BYTES);

        auto copy = copy_page(orig);

        // Pinning gives raw access, so it has to split the copy off first
        void *p = pin_ok(copy);
        TEST_ASSERT_EQUAL_MEMORY(before, p, PAGE_BYTES);

        memcpy(p, after, PAGE_BYTES);
        unpin_ok(copy);

        assert_page_equals(orig, before);
        assert_page_equals(copy, after);
    }

    void test_pin_splits_cow_original() {
        auto orig = alloc_zero(Permissions::RW, true);

        static Byte before[PAGE_BYTES], after[PAGE_BYTES];
        fill_seq(before, PAGE_BYTES, 3);
        fill_seq(after, PAGE_BYTES, 4);
        write_ok(orig, 0, before, PAGE_BYTES);

        auto copy = copy_page(orig);

        void *p = pin_ok(orig);
        TEST_ASSERT_EQUAL_MEMORY(before, p, PAGE_BYTES);

        memcpy(p, after, PAGE_BYTES);
        unpin_ok(orig);

        assert_page_equals(copy, before);
        assert_page_equals(orig, after);
    }

    void test_pin_split_zero_page_leaves_others_zero() {
        auto a = alloc_zero(Permissions::RW, true);
        auto b = alloc_zero(Permissions::RW, true);

        void *p = pin_ok(a);
        fill_seq(wbuf, PAGE_BYTES, 5);
        memcpy(p, wbuf, PAGE_BYTES);
        unpin_ok(a);

        assert_page_equals(a, wbuf);
        assert_page_zero(b);

        // A zero page allocated afterwards is also unaffected
        auto c = alloc_zero(Permissions::RW, true);
        assert_page_zero(c);
    }

    void test_pin_shared_page_is_not_split() {
        // Shared pages are meant to keep sharing: raw writes must show up in every handle
        auto orig = alloc_zero(Permissions::RW, false);
        auto copy = copy_page(orig);

        void *p = pin_ok(copy);
        fill_seq(wbuf, PAGE_BYTES, 6);
        memcpy(p, wbuf, PAGE_BYTES);
        unpin_ok(copy);

        assert_page_equals(orig, wbuf);
        assert_page_equals(copy, wbuf);
    }

    void test_copy_splits_pinned_cow_page() {
        // While a CoW page is pinned, writes through the pointer bypass CoW. So copying
        // a pinned page must not leave the copy sharing data with the pinned memory.
        auto orig = alloc_zero(Permissions::RW, true);

        static Byte before[PAGE_BYTES], after[PAGE_BYTES];
        fill_seq(before, PAGE_BYTES, 7);
        fill_seq(after, PAGE_BYTES, 8);
        write_ok(orig, 0, before, PAGE_BYTES);

        void *p = pin_ok(orig);
        auto copy = copy_page(orig);

        // Raw write through the pinned pointer, after the copy was made
        memcpy(p, after, PAGE_BYTES);
        unpin_ok(orig);

        assert_page_equals(copy, before);
        assert_page_equals(orig, after);
    }

    void test_pin_requires_permissions() {
        // Read-only page: RW pin refused, READ pin fine
        auto ro = alloc_zero(Permissions::READ);

        auto res = retry([&] { return pm().try_pin_page(ro, Permissions::RW); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::ACCES, error);

        void *p = pin_ok(ro, Permissions::READ);
        static Byte zeros[PAGE_BYTES];
        memset(zeros, 0, PAGE_BYTES);
        TEST_ASSERT_EQUAL_MEMORY(zeros, p, PAGE_BYTES);
        unpin_ok(ro);

        // Write-only page: READ pin refused, WRITE pin fine
        auto wo = alloc_zero(Permissions::WRITE);

        res = retry([&] { return pm().try_pin_page(wo, Permissions::READ); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::ACCES, error);

        pin_ok(wo, Permissions::WRITE);
        unpin_ok(wo);
    }

    void test_pin_invalid_page_faults() {
        // Ask only for WRITE, which INVALID has, so the only possible failure is EFAULT
        PageDataDescriptor bad = PageDataDescriptor::INVALID;
        auto res = retry([&] { return pm().try_pin_page(bad, Permissions::WRITE); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::FAULT, error);

        PageDataDescriptor def;
        res = retry([&] { return pm().try_pin_page(def, Permissions::WRITE); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::FAULT, error);
    }

    void test_unpin_invalid_page_faults() {
        auto res = retry([&] { return pm().try_unpin_page(PageDataDescriptor::INVALID); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::FAULT, error);
    }

    void test_pin_many_pages_at_once() {
        constexpr Size COUNT = 64;
        static_assert(COUNT <= MAX_PAGES);
        static void *ptrs[COUNT];

        alloc_many(vec_a, COUNT, true);
        write_all(vec_a, 1);

        for (Size i = 0; i < COUNT; ++i) {
            ptrs[i] = pin_ok(vec_a[i]);
        }

        // Pinned data is right, and no two pinned pages overlap
        for (Size i = 0; i < COUNT; ++i) {
            check_ptr(ptrs[i], i, 1);

            for (Size j = i + 1; j < COUNT; ++j) {
                const uintptr_t a = reinterpret_cast<uintptr_t>(ptrs[i]);
                const uintptr_t b = reinterpret_cast<uintptr_t>(ptrs[j]);
                const uintptr_t dist = a > b ? a - b : b - a;
                TEST_ASSERT_TRUE_MESSAGE(dist >= PAGE_BYTES, "pinned pages overlap");
            }
        }

        // Rewrite all of them through the pointers
        for (Size i = 0; i < COUNT; ++i) {
            write_ptr(ptrs[i], i, 2);
        }

        for (Size i = 0; i < COUNT; ++i) {
            unpin_ok(vec_a[i]);
        }

        verify_all(vec_a, 2);
    }

    void test_pinned_data_stable_while_other_pages_churn() {
        auto pinned = alloc_zero();
        void *p = pin_ok(pinned);
        write_ptr(p, 0, 1);

        // Use a pile of other pages, then free them again
        const Size churn = big_pages() / 4;
        alloc_many(vec_a, churn, true);
        write_all(vec_a, 2);
        verify_all(vec_a, 2);
        free_all(vec_a);

        // The pinned memory did not move or change
        check_ptr(p, 0, 1);
        unpin_ok(pinned);

        fill_page_pattern(pbuf, 0, 1);
        assert_page_equals(pinned, pbuf);
    }

    void test_pin_unpin_cycles_do_not_leak() {
        // Far more cycles than there are slots: a pin that leaked a slot would run out
        for (Size i = 0; i < 2 * num_slots; ++i) {
            auto page = alloc_zero();

            Byte *p = static_cast<Byte *>(pin_ok(page));
            p[0] = static_cast<Byte>(i & 0xFF);
            unpin_ok(page);

            Byte back = static_cast<Byte>(0);
            read_ok(page, 0, &back, 1);
            TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(i & 0xFF), static_cast<uint8_t>(back));

            free_ok(page);
        }
    }

    // --- Pinning big regions ---------------------------------------------

    void test_pin_half_of_16mib_at_once() {
        static void *pins[MAX_PAGES];

        const Size n = big_pages() / 2;
        alloc_many(vec_a, n, true);
        write_all(vec_a, 1);

        for (Size i = 0; i < n; ++i) {
            pins[i] = pin_ok(vec_a[i]);
        }

        for (Size i = 0; i < n; ++i) {
            check_ptr(pins[i], i, 1);
            write_ptr(pins[i], i, 2);
        }

        for (Size i = 0; i < n; ++i) {
            unpin_ok(vec_a[i]);
        }

        verify_all(vec_a, 2);
    }

    void test_pin_cow_copies_of_8mib_at_once() {
        // Pinning every copy splits all of them off the originals: 16MiB live by the end
        static void *pins[MAX_PAGES];

        const Size n = big_pages() / 2;
        alloc_many(vec_a, n, true);
        write_all(vec_a, 1);
        copy_all(vec_a, vec_b);

        for (Size i = 0; i < n; ++i) {
            pins[i] = pin_ok(vec_b[i]);
        }

        for (Size i = 0; i < n; ++i) {
            check_ptr(pins[i], i, 1);
            write_ptr(pins[i], i, 2);
        }

        for (Size i = 0; i < n; ++i) {
            unpin_ok(vec_b[i]);
        }

        verify_all(vec_a, 1);
        verify_all(vec_b, 2);
    }

    // ========================================================================
    // Freeing invalid pages
    // ========================================================================

    void test_free_invalid_page_faults() {
        PageDataDescriptor bad = PageDataDescriptor::INVALID;
        auto res = retry([&] { return pm().try_free_page(bad); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::FAULT, error);

        PageDataDescriptor def;
        res = retry([&] { return pm().try_free_page(def); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::FAULT, error);
    }

    // ========================================================================
    // Unsharing
    // ========================================================================

    void test_unshare_invalidates_other_handles() {
        auto a = alloc_zero(Permissions::RW, false);
        auto b = copy_page(a);
        auto c = copy_page(a);

        fill_seq(wbuf, PAGE_BYTES, 9);
        write_ok(a, 0, wbuf, PAGE_BYTES);

        // Keep `b`; `a` and `c` must stop working
        unshare_ok(b);

        auto res = retry([&] { return pm().try_read(a, 0, rbuf, 8); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::FAULT, error);

        res = retry([&] { return pm().try_read(c, 0, rbuf, 8); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::FAULT, error);

        res = retry([&] { return pm().try_write(c, 0, wbuf, 8); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::FAULT, error);

        // The page we kept still has its data and is fully usable
        assert_page_equals(b, wbuf);

        fill_seq(wbuf, PAGE_BYTES, 10);
        write_ok(b, 0, wbuf, PAGE_BYTES);
        assert_page_equals(b, wbuf);
    }

    void test_unshare_only_handle_is_harmless() {
        auto a = alloc_zero(Permissions::RW, false);

        fill_seq(wbuf, PAGE_BYTES, 11);
        write_ok(a, 0, wbuf, PAGE_BYTES);

        unshare_ok(a);

        assert_page_equals(a, wbuf);
    }

    void test_unshare_cow_page_does_nothing() {
        auto orig = alloc_zero(Permissions::RW, true);

        static Byte before[PAGE_BYTES], after[PAGE_BYTES];
        fill_seq(before, PAGE_BYTES, 12);
        fill_seq(after, PAGE_BYTES, 13);
        write_ok(orig, 0, before, PAGE_BYTES);

        auto copy = copy_page(orig);

        unshare_ok(orig);

        // Both handles still work, and still behave like CoW
        assert_page_equals(orig, before);
        assert_page_equals(copy, before);

        write_ok(copy, 0, after, PAGE_BYTES);
        assert_page_equals(orig, before);
        assert_page_equals(copy, after);
    }

    void test_unshare_then_copy_again() {
        auto a = alloc_zero(Permissions::RW, false);
        auto b = copy_page(a);

        fill_seq(wbuf, PAGE_BYTES, 14);
        write_ok(a, 0, wbuf, PAGE_BYTES);

        unshare_ok(b);

        // The kept handle can be shared again, and the new handles really share
        auto c = copy_page(b);
        assert_page_equals(c, wbuf);

        fill_seq(wbuf, PAGE_BYTES, 15);
        write_ok(c, 0, wbuf, PAGE_BYTES);
        assert_page_equals(b, wbuf);
    }

    void test_unshare_resets_full_refcount() {
        // Assumes the refcount tops out at 1023 references (see the max-references test)
        constexpr Size MAX_REFS = 1023;
        static_assert(MAX_REFS - 1 <= MAX_PAGES);

        auto orig = alloc_zero(Permissions::RW, false);

        vec_b.clear();
        for (Size i = 1; i < MAX_REFS; ++i) {
            vec_b.push(copy_page(orig));
        }

        // Full: no more copies
        auto res = retry([&] { return pm().try_copy_page(orig); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::NOMEM, error);

        // Dropping every other handle frees up all the references again
        unshare_ok(orig);

        for (Size i = 0; i < 8; ++i) {
            auto extra = copy_page(orig);
            (void) extra;
        }
    }

    void test_unshare_invalid_page_faults() {
        PageDataDescriptor bad = PageDataDescriptor::INVALID;
        auto res = retry([&] { return pm().try_unshare_page(bad); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::FAULT, error);

        PageDataDescriptor def;
        res = retry([&] { return pm().try_unshare_page(def); });
        TEST_ASSERT_FALSE(res.is_ok());
        TEST_ASSERT_EQUAL(Error::FAULT, error);
    }

    void test_unshare_many_shared_pages_big() {
        // Share 8MiB, then keep only the copy side of every page
        const Size n = big_pages() / 2;

        alloc_many(vec_a, n, false);
        write_all(vec_a, 1);
        copy_all(vec_a, vec_b);

        for (Size i = 0; i < n; ++i) {
            unshare_ok(vec_b[i]);
        }

        // Kept handles have the data
        verify_all(vec_b, 1);

        // Every original handle is dead
        for (Size i = 0; i < n; ++i) {
            auto res = retry([&] { return pm().try_read(vec_a[i], 0, rbuf, 8); });
            TEST_ASSERT_FALSE(res.is_ok());
            TEST_ASSERT_EQUAL(Error::FAULT, error);
        }
    }
}

#define RUN_PM_TEST(t)          \
    do {                        \
        reset_page_manager();   \
        RUN_TEST(t);            \
    } while (0)

void hamster_main() {
    UNITY_BEGIN();

    RUN_PM_TEST(test_default_descriptor_is_invalid);
    RUN_PM_TEST(test_zero_page_reads_zero);
    RUN_PM_TEST(test_zero_page_perms);
    RUN_PM_TEST(test_write_then_read_full_page);
    RUN_PM_TEST(test_write_then_read_partial);
    RUN_PM_TEST(test_partial_write_does_not_clobber_neighbors);
    RUN_PM_TEST(test_overwrite);
    RUN_PM_TEST(test_independent_pages);
    RUN_PM_TEST(test_read_only_page_rejects_write);
    RUN_PM_TEST(test_write_only_page_rejects_read);
    RUN_PM_TEST(test_write_only_page_accepts_write);
    RUN_PM_TEST(test_set_perms_takes_effect);
    RUN_PM_TEST(test_cow_copy_sees_original_data);
    RUN_PM_TEST(test_cow_write_to_copy_leaves_original);
    RUN_PM_TEST(test_cow_write_to_original_leaves_copy);
    RUN_PM_TEST(test_cow_write_changes_descriptor);
    RUN_PM_TEST(test_cow_copy_of_copy);
    RUN_PM_TEST(test_shared_copy_sees_writes);
    RUN_PM_TEST(test_free_page);
    RUN_PM_TEST(test_free_original_keeps_copy_alive);
    RUN_PM_TEST(test_free_copy_keeps_original_alive);
    RUN_PM_TEST(test_free_shared_copy_keeps_other_alive);
    RUN_PM_TEST(test_alloc_free_cycles_do_not_leak);
    RUN_PM_TEST(test_copy_free_cycles_do_not_leak);
    RUN_PM_TEST(test_recycled_page_is_zeroed);
    RUN_PM_TEST(test_invalid_descriptor_write_faults);
    RUN_PM_TEST(test_default_descriptor_write_faults);
    RUN_PM_TEST(test_invalid_descriptor_read_fails);
    RUN_PM_TEST(test_invalid_descriptor_copy_fails);
    RUN_PM_TEST(test_16mib_reads_zero);
    RUN_PM_TEST(test_16mib_write_sequential_verify_sequential);
    RUN_PM_TEST(test_16mib_write_sequential_verify_reverse);
    RUN_PM_TEST(test_16mib_write_scattered_verify_sequential);
    RUN_PM_TEST(test_16mib_write_sequential_verify_scattered);
    RUN_PM_TEST(test_16mib_overwrite);
    RUN_PM_TEST(test_16mib_untouched_pages_stay_zero);
    RUN_PM_TEST(test_16mib_page_boundary_bytes);
    RUN_PM_TEST(test_16mib_variable_sized_chunks);
    RUN_PM_TEST(test_16mib_free_and_refill);
    RUN_PM_TEST(test_16mib_recycled_pages_are_zeroed);
    RUN_PM_TEST(test_16mib_free_in_scattered_order_then_refill);
    RUN_PM_TEST(test_cow_8mib_diverge_write_copy);
    RUN_PM_TEST(test_cow_8mib_diverge_write_original);
    RUN_PM_TEST(test_cow_copies_do_not_consume_slots);
    RUN_PM_TEST(test_cow_16mib_free_original_keeps_copy);
    RUN_PM_TEST(test_cow_16mib_free_copy_keeps_original);
    RUN_PM_TEST(test_cow_partial_divergence);
    RUN_PM_TEST(test_cow_many_copies_of_one_page);
    RUN_PM_TEST(test_shared_8mib_both_views_agree);
    RUN_PM_TEST(test_shared_8mib_free_one_side);
    RUN_PM_TEST(test_mixed_cow_shared_and_plain_16mib);
    RUN_PM_TEST(test_shared_page_max_references);
    RUN_PM_TEST(test_cow_page_many_references);
    RUN_PM_TEST(test_pin_zero_page_is_zero);
    RUN_PM_TEST(test_pin_write_visible_to_read);
    RUN_PM_TEST(test_write_visible_through_pin);
    RUN_PM_TEST(test_pin_splits_cow_copy);
    RUN_PM_TEST(test_pin_splits_cow_original);
    RUN_PM_TEST(test_pin_split_zero_page_leaves_others_zero);
    RUN_PM_TEST(test_pin_shared_page_is_not_split);
    RUN_PM_TEST(test_copy_splits_pinned_cow_page);
    RUN_PM_TEST(test_pin_requires_permissions);
    RUN_PM_TEST(test_pin_invalid_page_faults);
    RUN_PM_TEST(test_unpin_invalid_page_faults);
    RUN_PM_TEST(test_pin_many_pages_at_once);
    RUN_PM_TEST(test_pinned_data_stable_while_other_pages_churn);
    RUN_PM_TEST(test_pin_unpin_cycles_do_not_leak);
    RUN_PM_TEST(test_pin_half_of_16mib_at_once);
    RUN_PM_TEST(test_pin_cow_copies_of_8mib_at_once);
    RUN_PM_TEST(test_free_invalid_page_faults);
    RUN_PM_TEST(test_unshare_invalidates_other_handles);
    RUN_PM_TEST(test_unshare_only_handle_is_harmless);
    RUN_PM_TEST(test_unshare_cow_page_does_nothing);
    RUN_PM_TEST(test_unshare_then_copy_again);
    RUN_PM_TEST(test_unshare_resets_full_refcount);
    RUN_PM_TEST(test_unshare_invalid_page_faults);
    RUN_PM_TEST(test_unshare_many_shared_pages_big);

    UNITY_END();
}
