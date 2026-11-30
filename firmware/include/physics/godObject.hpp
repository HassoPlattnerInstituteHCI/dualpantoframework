#pragma once

#include <deque>
#include <map>
#include <set>
#include <vector>

#include "hardware/panto.hpp"
#include "physics/godObjectAction.hpp"
#include "physics/hapticGraph.hpp"
#include "physics/indexedEdge.hpp"
#include "physics/obstacle.hpp"
#include "physics/passivityController.hpp"
#include "physics/rail.hpp"
#include "physics/hashtable.hpp"
#include "utils/vector.hpp"

/*
The speed control is in detail described in our Dropbox (Interaction Techniques Haptic in Unity):
https://www.dropbox.com/scl/fi/uljoe140fet2b53bjhr4y/DualPanto-Speed-Control.pptx?dl=0&rlkey=6k77wrfnb3oaxg186489tpinj
*/

enum TetherState {Inner, Active, Outer};
/* the handle can be in 3 states:
    1. Inner: the handle can freely move within a close radius around the god object without triggering speed control (otherwise there would always be force rendered, even if the player was just standing around).
    2. Active: the god object is under speed control. Its acceleration is proportional to the distance between god object and handle.
    3. Outer: out of outer tether radius. Multiple strategies to treat this scenario are described below.
*/

enum OutOfTetherStrategy {MaxSpeed, Exploration, Leash};
/* possible strategies when the handle is pushed out of the outer tether radius.
    MaxSpeed: the god object continues to move at max speed and the handle gets pushed back to the new god object position player. On the Unity side there could be an additional penalization (with auditory cues), e.g. that the player loses health points when moving out of the tether (in FPS).
    Exploration: the god object position doesn't update anymore and the game is paused (speed control is disabled). The handle can still collide with obstacles and is in exploration mode.
    Leash: the handle is "on leash" and can collide with obstacles. The god object is moving at max speed to the position of the handle (along the direct vector between both points). A weak constant pulling force indicates where the god object is.
*/

class GodObject
{
private:
    static constexpr double c_resolveDistance = 0.00001;
    static constexpr double c_tetherForcePullingBack = -0.5;
    static constexpr double c_tetherPockDistance = 500; // when tethered and collision with wall happens push the handle this far into the wall (along the direction of movement)
    static constexpr double c_railsTetherFactor = 0.75; // if speed control is enabled and the god object collides with a wall: move the god object by this factor along the vector between handle and god object. This enables jumping rails under speed control.

    Vector2D m_position;
    Vector2D m_tetherPosition;
    Vector2D m_movementDirection;
    Vector2D m_activeForce;
    std::map<uint16_t, Obstacle*> m_obstacles;
    portMUX_TYPE m_obstacleMutex;
    bool m_processingObstacleCollision;
    u_short m_numCollisions = 0; // for speed control; when the speed is controlled and a collision with multiple walls occurs (in a corner) then the 2nd collision must also be feelable
    bool m_doneColliding;
    Vector2D m_handleVelocity = Vector2D(0, 0);
    double m_dt = 0.001;
    // keeps wall and freeze from putting energy into the handle, see PassivityController
    PassivityController m_passivity;
    bool m_inContact = false;
    // the contact spring doesn't get stronger than this, so the damping keeps some motor power. A force, not a
    // depth: a handle that needs a softer spring reaches the same force, only a bit deeper in the wall.
    static constexpr double c_maxSpringForce = 0.5625; // 0.375 * 1.5 mm
    // the handles differ a bit, so the force gains are per handle
    uint8_t m_pantoIndex = 0;
    // contact spring and damping, from the hardware config until 0xAC changes them. Floats, so that the
    // serial task can write them while the physics task reads them.
    float m_stiffness = 0;
    float m_damping = 0;
    float m_maxAddedDamping = -1;
    std::set<uint16_t>* m_possibleCollisions;
    std::deque<GodObjectAction*> m_actionQueue;

    // tether related properties
    bool m_tethered = true;
    double m_tetherFactor = 0.01;
    Vector2D m_lastErrorTether;
    double m_tetherInnerRadius = 1;
    double m_tetherOuterRadius = 3;
    TetherState m_tetherState = Inner;
    double m_tetherSafeZonePadding = 0; // padding on the inner border to avoid that the tether gets pushed into the free moving zone immediately once the inner radius is passed
    OutOfTetherStrategy m_tetherStrategy = Leash;
    bool m_tetherPockEnabled = true;

    // haptic graph related properties
    static const uint16_t c_graphEngageMs = 200; // the force fades in on entering a graph so that the handle doesn't get kicked into the node
    std::map<uint16_t, HapticGraph*> m_graphs;
    HapticGraph* m_activeGraph = nullptr; // set while the handle is on a graph; walls and speed control don't apply then
    uint16_t m_activeGraphId = 0;
    HapticGraph::Position m_graphPosition;
    unsigned long m_graphEnteredAt = 0;
    bool m_graphStateChanged = false;

    Hashtable m_hashtable;

    // returns if the handle is on a graph
    bool moveOnGraph(Vector2D handlePosition, bool isTweening);
    void enterGraph(uint16_t id, HapticGraph* graph, HapticGraph::Position position, Vector2D handlePosition);
    void leaveGraph();

public:
    GodObject(Vector2D position = Vector2D(), uint8_t pantoIndex = 0);
    ~GodObject();
    void setMovementDirection(Vector2D movementDirection);
    void update();
    void dumpHashtable();
    bool move(bool isTweening, bool isFrozen);
    Vector2D checkCollisions(Vector2D targetPoint, Vector2D currentPosition);
    void createObstacle(uint16_t id, std::vector<Vector2D> points, bool passable);
    void createRail(uint16_t id, std::vector<Vector2D> points, double displacement);
    void addToObstacle(uint16_t id, std::vector<Vector2D> points);
    void removeObstacle(uint16_t id);
    void enableObstacle(uint16_t id, bool enable = true);
    void createGraph(uint16_t id, double captureRadius, double junctionRadius, double breakawayDistance, double p, double i, double d);
    void addGraphNodes(uint16_t id, const std::vector<HapticGraph::NodeData>& nodes);
    // returns false if the graph or one of the nodes doesn't exist
    bool addGraphEdges(uint16_t id, const std::vector<std::pair<uint16_t, uint16_t>>& edges);
    void removeGraph(uint16_t id);
    void enableGraph(uint16_t id, bool enable = true);
    void setGraphSinks(uint16_t id, double radius, double depth);
    // returns if the handle entered or left a graph since the last call
    bool consumeGraphStateChange();
    bool isOnGraph();
    uint16_t getActiveGraphId();
    Vector2D getPosition();
    // moves the god object, for the contact calibration: while frozen, the handle is held at it
    void setPosition(Vector2D position);
    Vector2D getActiveForce();
    // wall: only pushes out and only damps across the wall; otherwise (freeze) holds the handle at the god object
    Vector2D getCollisionForce(Vector2D godObjectPosition, Vector2D handlePosition, bool wall = true);
    void setHandleVelocity(Vector2D velocity, double dt);
    // negative or NaN: back to the hardware config (for the maximum: the default of the passivity controller)
    void setContactParameters(float stiffness, float damping, float maxAddedDamping);
    // the damping the passivity controller added in the last frame, 0 without contact
    double addedDamping() const;
    bool inContact() const;
    float contactStiffness() const;
    float contactDamping() const;
    // negative: the default of the passivity controller
    float maxAddedDamping() const;
    // after move(): ends the energy count of a contact that is over
    void endFrame();
    Vector2D getTetherForce(Vector2D error);
    void renderForce(Vector2D collisionForce, Vector2D tetherForce);
    bool processTetheringForce(Vector2D handlePosition, bool lastCollisionState);
    bool getProcessingObstacleCollision();
    bool getDoneColliding();
    bool tethered();
    void setSpeedControl(bool active, double tetherFactor, double innerTetherRadius, double outerTetherRadius, OutOfTetherStrategy strategy, bool pockEnabled);
    void reset();
};
