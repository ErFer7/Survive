#pragma once

#include "entity_list_reference.h"
#include "gameplay/entity.h"
#include "types.h"

#define ENTITY_BLOCK_LENGTH 1024

struct EntityBlock {
    Entity entities[ENTITY_BLOCK_LENGTH];
    uint32_t size;
    EntityBlock *previous;
    EntityBlock *next;
};

struct EntityList {
    EntityBlock *head;
    EntityBlock *tail;
    uint32_t size;
};

struct EntityListIterator {
    EntityListReference reference;
    Entity *entity;
};

// TODO: Refactor these struct accesses
static inline void init_entity_list_iterator(EntityListIterator *iterator, EntityList *entities) {
    iterator->reference.block = entities->head;
    iterator->reference.block_index = 0;

    if (entities->head != nullptr && entities->head->size > 0) {
        iterator->entity = &entities->head->entities[0];
    } else {
        iterator->entity = nullptr;
    }
}

static inline void init_entity_block(EntityBlock *block, EntityBlock *previous) {
    block->size = 0;
    block->previous = previous;
    block->next = nullptr;

    if (previous != nullptr) {
        previous->next = block;
    }
}

static inline Entity *allocate_entity_on_block(EntityBlock *block) {
    Entity *entity = &block->entities[block->size];
    entity->reference.block = block;
    entity->reference.block_index = block->size;

    block->size++;

    return entity;
}

static inline void init_entity_list(EntityList *entities) {
    entities->head = nullptr;
    entities->tail = nullptr;
    entities->size = 0;
}

static inline EntityBlock *allocate_entity_block(EntityList *entities) {
    EntityBlock *block = malloc(sizeof(EntityBlock));
    init_entity_block(block, entities->tail);

    if (entities->head == nullptr) {
        entities->head = block;
    }

    entities->tail = block;

    return block;
}

static inline Entity *allocate_entity(EntityList *entities) {
    entities->size++;

    if (entities->tail != nullptr && entities->tail->size < ENTITY_BLOCK_LENGTH) {
        return allocate_entity_on_block(entities->tail);
    }

    EntityBlock *block = allocate_entity_block(entities);

    return allocate_entity_on_block(block);
}

// Returns the entity that replaced the removed entity
// TODO: Dealloc empty blocks
static inline Entity *remove_entity(EntityList *entities, EntityListReference reference) {
    Entity *replacement = nullptr;

    if (reference.block_index < reference.block->size - 1) {
        reference.block->entities[reference.block_index] = entities->tail->entities[entities->tail->size - 1];
        replacement = &reference.block->entities[reference.block_index];
        replacement->reference.block = reference.block;
        replacement->reference.block_index = reference.block_index;
    }

    entities->tail->size--;
    entities->size--;

    return replacement;
}

// TODO: Refactor these struct accesses
static inline EntityListIterator *iterate_on_entity_list(EntityListIterator *iterator) {
    iterator->reference.block_index++;

    if (iterator->reference.block_index < iterator->reference.block->size) {
        iterator->entity = &iterator->reference.block->entities[iterator->reference.block_index];
        return iterator;
    }

    iterator->reference.block = iterator->reference.block->next;
    iterator->reference.block_index = 0;

    if (iterator->reference.block == nullptr || iterator->reference.block->size == 0) {
        return nullptr;
    }

    iterator->entity = &iterator->reference.block->entities[iterator->reference.block_index];

    return iterator;
}

static inline void free_entity_list(EntityList *entities) {
    EntityBlock *block = entities->head;

    while (block != nullptr) {
        EntityBlock *next = block->next;

        free(block);

        block = next;
    }

    entities->head = nullptr;
    entities->tail = nullptr;
    entities->size = 0;
}
