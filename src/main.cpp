
#include "rl.h"

#define AFTER_HOURS_INPUT_VALIDATION_ASSERT
#define AFTER_HOURS_ENTITY_HELPER
#define AFTER_HOURS_ENTITY_QUERY
#define AFTER_HOURS_SYSTEM
#define AFTER_HOURS_USE_RAYLIB
// afterhours 0e9da886 headers trip -Wshadow (animation/track.h: on_step
// shadows Track::step) and -Wfloat-conversion (raylib drawing_helpers.h:
// CheckCollisionPointLine threshold) under this TU's -Werror flags. Scope
// the suppression to the vendored headers; tetr's own code keeps both.
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wfloat-conversion"
#endif
#include "afterhours/ah.h"
#include "afterhours/src/developer.h"
#include "afterhours/src/plugin.h"
#include "afterhours/src/plugins/animation/timeline.h"
#include "afterhours/src/plugins/camera.h"
#include "afterhours/src/plugins/particles.h"
#include "afterhours/src/plugins/input_system.h"
#include "afterhours/src/plugins/window_manager.h"
#ifdef __clang__
#pragma clang diagnostic pop
#endif
#include <cassert>

//
#include "piece_data.h"
using namespace afterhours;

// vec2 and distance_sq are afterhours' own now (afterhours::vec2 /
// afterhours::distance_sq, re-exported globally by developer.h at
// 0e9da886); tetr's identical copies collided with them. Brought in by
// `using namespace afterhours` below.

//
const int map_h = 33;
const int map_w = 12;

const float keyReset = 0.10f;
const float dropReset = 0.20f;
const float rotateReset = 0.10f;

const float sz = 20;
// Screen position of the board's top-left cell; applied by the camera.
const vec2 board_origin = {160, 40};
const float szm = 0.8f;

float TR = 0.25f;

std::vector<vec2> get_pips(const vec2 &pos, const std::array<int, 16> &sh) {
  std::vector<vec2> my_pips;
  for (size_t i = 0; i < 4; i++) {
    for (size_t j = 0; j < 4; j++) {
      if (sh[j * 4 + i] == 0)
        continue;
      my_pips.push_back({
          pos.x + (i * sz),
          pos.y + (j * sz),
      });
    }
  }
  return my_pips;
}

bool will_collide(EntityID id, vec2 pos, const std::array<int, 16> &shape);
struct PieceType;
void lock_entity(Entity &entity, const vec2 &pos, const PieceType &pt);

// These are not real header files, im just
// hijacking the include to paste the files here in this order
//
#include "colors.h"
//
#include "components.h"
//
#include "query.h"
//

enum class InputAction {
  None,
  Left,
  Right,
  Rotate,
  Down,
  Drop,
};

inline int to_int(InputAction action) {
  return static_cast<int>(action);
}

inline InputAction from_int(int value) {
  return static_cast<InputAction>(value);
}

using ::afterhours::input;
//
#include "systems.h"
//

auto get_mapping() {
  std::map<InputAction, input::ValidInputs> mapping;
  mapping[InputAction::Left] = {
      raylib::KEY_LEFT,
      input::GamepadAxisWithDir{
          .axis = raylib::GAMEPAD_AXIS_LEFT_X,
          .dir = -1,
      },
  };

  mapping[InputAction::Right] = {
      raylib::KEY_RIGHT,
      input::GamepadAxisWithDir{
          .axis = raylib::GAMEPAD_AXIS_LEFT_X,
          .dir = 1,
      },
  };

  mapping[InputAction::Rotate] = {
      raylib::KEY_UP,                                       //
      raylib::GamepadButton::GAMEPAD_BUTTON_RIGHT_FACE_DOWN //
  };

  mapping[InputAction::Down] = {
      raylib::KEY_DOWN,                                     //
      raylib::GamepadButton::GAMEPAD_BUTTON_RIGHT_FACE_LEFT //
  };

  mapping[InputAction::Drop] = {
      raylib::KEY_SPACE,                                  //
      raylib::GamepadButton::GAMEPAD_BUTTON_RIGHT_FACE_UP //
  };
  return mapping;
}

struct RenderFPS : System<window_manager::ProvidesCurrentResolution> {
  virtual void for_each_with(
      const Entity &,
      const window_manager::ProvidesCurrentResolution &pCurrentResolution,
      float) const override {
    raylib::DrawFPS((int)(pCurrentResolution.width() - 80), 0);
  }
};

void enforce_singletons(SystemManager &systems) {
  systems.register_update_system(
      std::make_unique<afterhours::developer::EnforceSingleton<Grid>>());
}

int main(void) {
  const int screenWidth = 720;
  const int screenHeight = 720;

  raylib::InitWindow(screenWidth, screenHeight, "tetr-afterhours");
  raylib::SetTargetFPS(200);

  SystemManager systems;

  // sophie: the one host entity for all singletons. Installable plugins
  // (afterhours 0e9da886, PluginContext) own their singleton components
  // and EnforceSingleton checks; tetr only adds its own three here.
  // Input runs at Stage::PreUpdate now, so held_actions() reads this
  // frame's input instead of last update pass's.
  {
    auto &entity = EntityHelper::createEntity();
    entity.addComponent<NextPieceHolder>();
    entity.addComponent<Grid>();
    entity.addComponent<LineBurst>();
    entity.addComponent<ScreenShake>();
    EntityHelper::registerSingleton<NextPieceHolder>(entity);
    EntityHelper::registerSingleton<Grid>(entity);
    EntityHelper::registerSingleton<ScreenShake>(entity);
    PluginContext(systems, entity)
        .use(InputPlugin::from_enum<InputAction>(get_mapping()))
        .use(WindowManagerPlugin{
            .target_fps = 200,
            .resolution =
                window_manager::Resolution{screenWidth, screenHeight}})
        .use(CameraPlugin{.zoom = 1.f});
  }

  for (int i = 0; i < map_w; i += 4) {
    auto &ground = EntityHelper::createEntity();
    ground.addComponent<Transform>(vec2{sz * (float)i, (map_h - 1) * sz});
    ground.addComponent<IsGround>();
    ground.addComponent<HasCollision>();
    ground.addComponent<PieceType>(0);
  }
  EntityHelper::merge_entity_arrays();

  // debug systems (plugin singletons already enforce themselves via
  // PluginContext::ensure_singleton)
  { enforce_singletons(systems); }

  // updates
  {
    systems.register_update_system(std::make_unique<SpawnPieceIfNoneFalling>());
    systems.register_update_system(std::make_unique<ForceDrop>());
    systems.register_update_system(std::make_unique<Rotate>());
    systems.register_update_system(std::make_unique<Move>());
    systems.register_update_system(std::make_unique<Fall>());
    systems.register_update_system(std::make_unique<ClearLine>());
    systems.register_update_system(std::make_unique<UpdateLineBurst>());
    systems.register_update_system(std::make_unique<ShakeCamera>());
  }

  // renders
  {
    systems.register_render_system(
        [](float) { raylib::ClearBackground(color::BACKGROUND); });
    camera::register_begin_camera(systems);
    systems.register_render_system(std::make_unique<RenderPanels>());
    systems.register_render_system(std::make_unique<RenderGrid>());
    systems.register_render_system(std::make_unique<RenderPiece>());
    systems.register_render_system(std::make_unique<RenderGhost>());
    systems.register_render_system(std::make_unique<RenderPreview>());
    systems.register_render_system(std::make_unique<RenderLineBurst>());
    camera::register_end_camera(systems);
    systems.register_render_system(std::make_unique<RenderFPS>());
  }

  while (!raylib::WindowShouldClose()) {
    raylib::BeginDrawing();
    { systems.run(raylib::GetFrameTime()); }
    raylib::EndDrawing();
  }

  raylib::CloseWindow();

  return 0;
}
