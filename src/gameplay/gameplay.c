#include "gameplay/gameplay.h"

#include "gameplay/cell.h"
#include "gameplay/enemy.h"
#include "gameplay/player.h"
#include "interface/text.h"
#include "scenes/scene_context.h"
#include "types.h"
#include "utils/random.h"
#include "utils/vector.h"

void init_gameplay(Gameplay *gameplay,
                   VectorU view_size,
                   VectorU parent_size,
                   SceneTransition *gameover_transition_ptr,
                   Text *stamina_info_ptr,
                   Text *score_info_ptr,
                   Text *powerup_info_ptr,
                   struct ncplane *scene_plane) {
    init_world(&gameplay->world);

    init_view(&gameplay->view,
              VECTOR_ZERO,
              view_size,
              parent_size,
              DEFAULT_BACKGROUND,
              scene_plane,
              &gameplay->world_mutex);

    init_entity_list(&gameplay->entities);

    pthread_mutex_init(&gameplay->world_mutex, nullptr);

    gameplay->player_ptr = nullptr;
    gameplay->gameover_transition_ptr = malloc(sizeof(SceneTransition));
    gameplay->stamina_info_ptr = stamina_info_ptr;
    gameplay->score_info_ptr = score_info_ptr;
    gameplay->powerup_info_ptr = powerup_info_ptr;
    gameplay->score = 0;
    gameplay->player_stamina = PLAYER_MAX_STAMINA;
    gameplay->player_powerup_time = 0.0f;
    gameplay->lock_view = false;

    memcpy(gameplay->gameover_transition_ptr, gameover_transition_ptr, sizeof(SceneTransition));
}

void start_gameplay(Gameplay *gameplay,
                    bool restart,
                    VectorU size,
                    bool enable_terrain_generation,
                    bool enable_powerup_generation,
                    bool lock_view) {
    partially_free_gameplay(gameplay);

    gameplay->lock_view = restart ? gameplay->lock_view : lock_view;

    VectorU world_size = restart ? gameplay->world.cell_matrix.size : size;
    bool terrain_generation = restart ? gameplay->world.has_terrain : enable_terrain_generation;
    bool powerup_generation = restart ? gameplay->world.has_powerup : enable_powerup_generation;

    generate_world(&gameplay->world, world_size, terrain_generation, powerup_generation);
    create_player(gameplay, divide_vector_by_scalar(vector_u_to_vector(world_size), 2));

    gameplay->view.position = gameplay->player_ptr->position;
    gameplay->score = 0;
    gameplay->player_stamina = PLAYER_MAX_STAMINA;
    gameplay->player_powerup_time = 0.0f;

    update_score_info(gameplay);
    update_stamina_info(gameplay);
    update_powerup_info(gameplay);
}

void create_player(Gameplay *gameplay, Vector position) {
    Entity *entity = allocate_entity(&gameplay->entities);
    gameplay->player_ptr = entity;

    init_player_entity(gameplay->player_ptr, get_cell_ptr_vec(&gameplay->world.cell_matrix, position), position);
}

void create_enemy(Gameplay *gameplay, Vector position) {
    Entity *entity = allocate_entity(&gameplay->entities);

    init_enemy_entity(entity, get_cell_ptr_vec(&gameplay->world.cell_matrix, position), position);
}

void update_enemy_behavior(Gameplay *gameplay, Entity *enemy, bool flee) {
    if (!is_entity_active(enemy)) {
        return;
    }

    Vector target = gameplay->player_ptr->position;
    Vector position = enemy->position;
    bool has_free_path = true;

    int32_t target_direction_x = 0;

    if (target.x > position.x) {
        target_direction_x = flee ? -1 : 1;
    } else if (target.x < position.x) {
        target_direction_x = flee ? 1 : -1;
    }

    int32_t target_direction_y = 0;

    if (target.y > position.y) {
        target_direction_y = flee ? -1 : 1;
    } else if (target.y < position.y) {
        target_direction_y = flee ? 1 : -1;
    }

    Cell *target_cell = get_cell_ptr_vec(&gameplay->world.cell_matrix,
                                         VECTOR(position.x + target_direction_x, position.y + target_direction_y));

    has_free_path = target_cell->type == VOID || target_cell->type == PLAYER;

    if (has_free_path) {
        enemy->direction = VECTOR(target_direction_x, target_direction_y);

        return;
    }

    float distances[8];
    float optimal_distance = flee ? 0 : INFINITY;
    uint32_t direction_index;
    Vector adjacent_position_vector;

    uint32_t distance_index = 0;

    for (int32_t j = position.y - 1; j < position.y + 2; j++) {
        for (int32_t k = position.x - 1; k < position.x + 2; k++) {
            if (j != position.y || k != position.x) {
                adjacent_position_vector = VECTOR(k, j);
                Cell *cell = get_cell_ptr_vec(&gameplay->world.cell_matrix, adjacent_position_vector);

                float penalty = j == enemy->previous_position.y && k == enemy->previous_position.x ? 1.0f : 0.0f;

                if (cell->type == VOID) {
                    distances[distance_index] = vector_distance(adjacent_position_vector, target) + penalty;
                } else {
                    distances[distance_index] = INFINITY;
                }

                distance_index++;
            }
        }
    }

    for (uint32_t j = 0; j < 8; j++) {
        // TODO: Refactor this
        if (flee) {
            if (optimal_distance < distances[j] && distances[j] < INFINITY) {
                optimal_distance = distances[j];
                direction_index = j;
            }
        } else {
            if (optimal_distance > distances[j]) {
                optimal_distance = distances[j];
                direction_index = j;
            }
        }
    }

    enemy->direction = DIRECTIONS[direction_index];  // FIX: The sanitizer caught a read segfault here once
}

// TODO: This will probably need a refactor
void update_entities_status(Gameplay *gameplay) {
    EntityListIterator iterator;
    EntityListIterator *it = &iterator;

    init_entity_list_iterator(it, &gameplay->entities);

    pthread_mutex_lock(&gameplay->world_mutex);
    while (it != nullptr) {
        Entity *entity = it->entity;

        while (!is_entity_active(entity)) {
            entity = remove_entity(&gameplay->entities, entity->reference);

            if (entity == nullptr) {
                // The last enemy was dead
                pthread_mutex_unlock(&gameplay->world_mutex);
                return;
            }
        }

        const float speed = entity->cell_ptr->type == PLAYER ? PLAYER_SPEED : ENEMY_SPEED;

        if (update_and_check_movement_accumulator(entity, speed)) {
            enum CellType killed_type = VOID;
            Vector new_position = add_vector(entity->position, entity->direction);
            Cell *new_cell = get_cell_ptr_vec(&gameplay->world.cell_matrix, new_position);
            bool can_move = solve_collision(gameplay, entity, new_cell, &killed_type);

            if (killed_type == PLAYER) {
                memcpy(gameplay->gameover_transition_ptr->enter_args, &gameplay->score, sizeof(uint32_t));

                enum GameplayTransitionMode exit_transition_mode = GAMEOVER;

                memcpy(gameplay->gameover_transition_ptr->exit_args,
                       &exit_transition_mode,
                       sizeof(enum GameplayTransitionMode));

                transition(gameplay->gameover_transition_ptr);

                // If the player died we can just unlock and return, it's over
                pthread_mutex_unlock(&gameplay->world_mutex);
                return;
            } else if (killed_type == ENEMY) {
                gameplay->score += 10;
                update_score_info(gameplay);
            }

            if (can_move) {
                move_entity(entity, new_cell, new_position);
            } else {
                entity->direction = VECTOR_ZERO;
            }
        }

        it = iterate_on_entity_list(it);
    }
    pthread_mutex_unlock(&gameplay->world_mutex);
}

void handle_coin_pick(Gameplay *gameplay) {
    gameplay->player_stamina = PLAYER_MAX_STAMINA;
    gameplay->score++;

    generate_coin(&gameplay->world);

    if (gameplay->player_powerup_time == 0.0f) {
        generate_enemy(gameplay);
    }

    update_stamina_info(gameplay);
    update_score_info(gameplay);
}

void handle_powerup_pick(Gameplay *gameplay) {
    gameplay->player_powerup_time = PLAYER_MAX_POWERUP_TIME;

    update_powerup_info(gameplay);
}

void generate_enemy(Gameplay *gameplay) {
    Vector position =
        get_random_empty_position(&gameplay->world, true, gameplay->player_ptr->position, MIN_ENEMY_SPAWN_DISTANCE);
    create_enemy(gameplay, position);
}

void partially_free_gameplay(Gameplay *gameplay) {
    free_world(&gameplay->world);
    free_entity_list(&gameplay->entities);

    gameplay->player_ptr = nullptr;
}

void free_gameplay(Gameplay *gameplay) {
    partially_free_gameplay(gameplay);
    free_view(&gameplay->view);

    if (gameplay->gameover_transition_ptr != nullptr) {
        free(gameplay->gameover_transition_ptr);
        gameplay->gameover_transition_ptr = nullptr;
    }

    pthread_mutex_destroy(&gameplay->world_mutex);
}
