//
// Created by tin on 2026-11-28.
//

#include "port.hpp"
#include "memory/constants.hpp"
#include "memory/page_manager.hpp"


namespace {
    constexpr size_t NUM_SLOTS = Hamster::PageManager::NUM_SLOTS_MAX;
    alignas(void *) Hamster::Byte page_manager_pool[Hamster::PageManager::slot_pool_size(NUM_SLOTS)];
    alignas(void *) Hamster::Byte page_manager_meta[Hamster::PageManager::metadata_block_size(NUM_SLOTS)];
}

DefaultPageManagerConfig default_page_manager_config{
    .num_slots = NUM_SLOTS,
    .slot_pool = page_manager_pool,
    .metadata_block = page_manager_meta
};




int main() {
    hamster_main();
}
