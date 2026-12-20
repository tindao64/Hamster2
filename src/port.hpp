//
// Created by tin on 2026-12-18.
//


#pragma once


#include <cstdint>

#include "main.hpp"
#include "memory/types.hpp"


// These must be implemented by all ports


struct DefaultPageManagerConfig {
    Hamster::Size num_slots;
    Hamster::Byte *slot_pool, *metadata_block;
};

extern DefaultPageManagerConfig default_page_manager_config;



