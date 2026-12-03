#pragma once

#include <notcurses/notcurses.h>
#include <pthread.h>

#include "gameplay/entity_list.h"
#include "gameplay/player.h"
#include "gameplay/view.h"
#include "gameplay/world.h"
#include "interface/text.h"
#include "types.h"

static const float MIN_ENEMY_SPAWN_DISTANCE = 20.0f;
static const float PLAYER_STAMINA_DECREASE_RATE = -10.0f;
static const float PLAYER_STAMINA_INCREASE_RATE = 15.0f;
static const float PLAYER_STAMINA_ON_POWERUP_DECREASE_RATE = -2.5f;
static const float PLAYER_STAMINA_ON_POWERUP_INCREASE_RATE = 60.0f;
static const float PLAYER_MAX_STAMINA = 100.0f;
static const float PLAYER_MAX_POWERUP_TIME = 30.0f;  // Seconds

struct Gameplay {
    World world;
    View view;
    EntityList entities;
    pthread_mutex_t world_mutex;
    SceneTransition *gameover_transition_ptr;
    Entity *player_ptr;
    Text *stamina_info_ptr;
    Text *score_info_ptr;
    Text *powerup_info_ptr;
    uint32_t score;
    float player_stamina;
    float player_powerup_time;
    bool lock_view;
};

void init_gameplay(Gameplay *gameplay,
                   VectorU view_size,
                   VectorU parent_size,
                   SceneTransition *gameover_transition_ptr,
                   Text *stamina_info_ptr,
                   Text *score_info_ptr,
                   Text *powerup_info_ptr,
                   struct ncplane *scene_plane);
void start_gameplay(Gameplay *gameplay,
                    bool restart,
                    VectorU size,
                    bool enable_terrain_generation,
                    bool enable_powerup_generation,
                    bool lock_view);
void create_player(Gameplay *gameplay, Vector position);
void create_enemy(Gameplay *gameplay, Vector position);
void update_enemy_behavior(Gameplay *gameplay, Entity *enemy, bool flee);
void update_entities_status(Gameplay *gameplay);
void handle_coin_pick(Gameplay *gameplay);
void handle_powerup_pick(Gameplay *gameplay);
void generate_enemy(Gameplay *gameplay);
void partially_free_gameplay(Gameplay *gameplay);
void free_gameplay(Gameplay *gameplay);

static inline void update_score_info(Gameplay *gameplay) {
    char score_str[11];

    snprintf(score_str, sizeof(score_str), "%010d", gameplay->score);
    set_single_line_text_content(gameplay->score_info_ptr, score_str, sizeof(score_str));
}

static inline void update_stamina_info(Gameplay *gameplay) {
    gameplay->stamina_info_ptr->foreground_color = gradient(gameplay->player_stamina / PLAYER_MAX_STAMINA, RED, YELLOW);

    char stamina_str[5];

    snprintf(stamina_str, sizeof(stamina_str), "%03d%%", (int32_t)gameplay->player_stamina);
    set_single_line_text_content(gameplay->stamina_info_ptr, stamina_str, sizeof(stamina_str));
}

static inline void update_powerup_info(Gameplay *gameplay) {
    gameplay->powerup_info_ptr->foreground_color =
        gradient(gameplay->player_powerup_time / PLAYER_MAX_POWERUP_TIME, VERY_DARK_GRAY, MAGENTA);

    char powerup_str[4];

    snprintf(powerup_str, sizeof(powerup_str), "%02ds", (int32_t)gameplay->player_powerup_time);
    set_single_line_text_content(gameplay->powerup_info_ptr, powerup_str, sizeof(powerup_str));
}

static inline void update_player_stamina(Gameplay *gameplay) {
    float change_rate = 0.0f;

    if (gameplay->player_ptr->speed_modifier < PLAYER_FAST_SPEED_MODIFIER &&
        gameplay->player_stamina < PLAYER_MAX_STAMINA) {
        change_rate = gameplay->player_powerup_time > 0.0f ? PLAYER_STAMINA_ON_POWERUP_INCREASE_RATE
                                                           : PLAYER_STAMINA_INCREASE_RATE;
    } else if (gameplay->player_ptr->speed_modifier > PLAYER_DEFAULT_SPEED_MODIFIER) {
        change_rate = gameplay->player_powerup_time > 0.0f ? PLAYER_STAMINA_ON_POWERUP_DECREASE_RATE
                                                           : PLAYER_STAMINA_DECREASE_RATE;
    } else {
        return;
    }

    gameplay->player_stamina += (1.0f / (float)UPDATE_FREQUENCY) * change_rate;

    if (gameplay->player_stamina > PLAYER_MAX_STAMINA) {
        gameplay->player_stamina = PLAYER_MAX_STAMINA;
    } else if (gameplay->player_stamina < 0.0f) {
        gameplay->player_stamina = 0.0f;
        gameplay->player_ptr->speed_modifier = PLAYER_DEFAULT_SPEED_MODIFIER;
    }

    update_stamina_info(gameplay);
}

static inline void update_player_powerup(Gameplay *gameplay) {
    if (gameplay->player_powerup_time > 0.0f) {
        gameplay->player_powerup_time -= (1.0f / (float)UPDATE_FREQUENCY);

        if (gameplay->player_powerup_time < 0.0f) {
            gameplay->player_powerup_time = 0.0f;
            generate_powerup(&gameplay->world);
        }

        enum Color player_color = gradient(gameplay->player_powerup_time / PLAYER_MAX_POWERUP_TIME, BLUE, MAGENTA);
        set_entity_color(gameplay->player_ptr, player_color);

        update_powerup_info(gameplay);
    }
}

static inline void update_player_behavior(Gameplay *gameplay, InputState *input_state) {
    handle_player_input(gameplay->player_ptr, input_state, gameplay->player_powerup_time > 0.0f);
    update_player_stamina(gameplay);
    update_player_powerup(gameplay);
}

static inline void update_enemies_behavior(Gameplay *gameplay) {
    EntityListIterator iterator;
    EntityListIterator *it = &iterator;

    init_entity_list_iterator(it, &gameplay->entities);

    // The enemies are allocated after the player, that's why there is this initial iteration here
    it = iterate_on_entity_list(it);

    while (it != nullptr) {
        update_enemy_behavior(gameplay, it->entity, gameplay->player_powerup_time > 0.0f);
        it = iterate_on_entity_list(it);
    }
}

static inline void update_gameplay(Gameplay *gameplay, InputState *input_state) {
    update_player_behavior(gameplay, input_state);
    update_enemies_behavior(gameplay);
    update_entities_status(gameplay);

    if (gameplay->player_ptr != nullptr && !gameplay->lock_view) {
        gameplay->view.position = gameplay->player_ptr->position;
    }
}

// TODO: Uninline this
static inline bool solve_collision(Gameplay *gameplay, Entity *entity, Cell *cell, enum CellType *killed_type) {
    if (entity->cell_ptr->type == PLAYER) {
        switch (cell->type) {
            case COIN:
                handle_coin_pick(gameplay);
                return true;
            case POWERUP:
                handle_powerup_pick(gameplay);
                return true;
            case VOID:
                return true;
            case ENEMY:
                if (gameplay->player_powerup_time > 0.0f) {
                    *killed_type = ENEMY;
                    deactivate_entity(cell->entity_ptr);  // Only needed for enemies
                    return true;
                }

                *killed_type = PLAYER;
                return false;
            default:
                return false;
        }
    } else if (entity->cell_ptr->type == ENEMY) {
        switch (cell->type) {
            case VOID:
                return true;
            case PLAYER:
                if (gameplay->player_powerup_time > 0.0f) {
                    *killed_type = ENEMY;
                    deactivate_entity(entity);  // Only needed for enemies
                } else {
                    *killed_type = PLAYER;
                }

                return false;
            default:
                return false;
        }
    }

    return false;
}

static inline void draw_gameplay(Gameplay *gameplay) { draw_world_on_view(&gameplay->view, &gameplay->world); }

static inline void resize_gameplay_view(Gameplay *gameplay, VectorU size) { resize_view(&gameplay->view, size); }
