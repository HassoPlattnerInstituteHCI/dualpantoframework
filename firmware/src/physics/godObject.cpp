#include "physics/godObject.hpp"

#include "config/config.hpp"
#include "physics/contactForce.hpp"
#include "utils/serial.hpp"

GodObject::GodObject(Vector2D position, uint8_t pantoIndex)
    : m_position(position), m_tetherPosition(position), m_obstacleMutex(portMUX_INITIALIZER_UNLOCKED), m_possibleCollisions(new std::set<uint16_t>())
{
    m_pantoIndex = pantoIndex < 2 ? pantoIndex : 0;
    setContactParameters(-1, -1, -1);
}

GodObject::~GodObject()
{
    delete m_possibleCollisions;
    for (auto& graph : m_graphs)
    {
        delete graph.second;
    }
}

void GodObject::setMovementDirection(Vector2D movementDirection)
{
    m_movementDirection = movementDirection;
}

void GodObject::update()
{
    if (m_actionQueue.empty())
    {
        return;
    }

    portENTER_CRITICAL(&m_obstacleMutex);
    for (auto i = 0; i < obstacleChangesPerFrame && !m_actionQueue.empty(); ++i)
    {
        auto action = m_actionQueue.front();
        m_actionQueue.pop_front();
        switch (action->m_type)
        {
        case HT_ENABLE_EDGE:
        {
            m_hashtable.add(action->m_data.m_obstacleId);
            break;
        }
        case HT_DISABLE_EDGE:
        {
            //m_hashtable.remove(action->m_data.m_obstacleId);
            break;
        }
        case GO_REMOVE_OBSTACLE:
        {
            try{

            delete m_obstacles.at(action->m_data.m_obstacleId);
            m_obstacles.erase(action->m_data.m_obstacleId);
            } catch (const std::out_of_range &oor){
                DPSerial::sendInstantDebugLog("Could not remove obstacle");
            }
            break;
        }
        default:
        {
            break;
        }
        }
        delete action;
    }
    portEXIT_CRITICAL(&m_obstacleMutex);
}

void GodObject::dumpHashtable()
{
    portENTER_CRITICAL(&m_obstacleMutex);
    //m_hashtable.print();
    portEXIT_CRITICAL(&m_obstacleMutex);
}

// returns if force is applied or not
bool GodObject::move(bool isTweening, bool isFrozen)
{
    auto lastState = m_processingObstacleCollision;
    // if the number of collisions increased since the last frame then we ran into a corner
    auto lastNumCollisions = m_numCollisions;

    m_processingObstacleCollision = false;


    Vector2D nextGoPosition;
    Vector2D handlePosition = m_position + m_movementDirection;
    if (isFrozen){
        renderForce(getCollisionForce(m_position, handlePosition, false), Vector2D(0,0));
        return true;
    }
    if (moveOnGraph(handlePosition, isTweening))
    {
        // a transition keeps control of the motors, the god object just follows along the graph
        return !isTweening;
    }
//    if (isTweening) {
//        m_position = handlePosition;
//        if (m_tethered) {
//            m_tetherPosition = handlePosition;
//        }
//        return false;
//    }
    float movementStepLength = m_movementDirection.length(); // only used for tethering
    if (m_tethered && !isTweening) {
        double distHandleToGo = m_movementDirection.length();
        if ((distHandleToGo < m_tetherInnerRadius) || (m_tetherState!=Outer && (distHandleToGo > 10))) {
            // the latter condition can happen at startup of the device.
            // in this case we don't want to apply forces.
            m_tetherState = Inner;
            return false;
        }
        // find out the current tether state
        if (distHandleToGo > m_tetherInnerRadius && distHandleToGo < m_tetherOuterRadius){
            m_tetherState = Active;
        } else {
            m_tetherState = Outer;
        }
        // the speed of the god object increases proportionally with the distance bw handle and go. The max speed of the go is dependent on the outer tether radius.
        movementStepLength = min(m_tetherOuterRadius, distHandleToGo);

        // this is the movement of the god object that follows the tether
        if (distHandleToGo != 0)
        {
            nextGoPosition = m_position + (m_movementDirection.normalize() * movementStepLength * m_tetherFactor);
        } else {
            nextGoPosition = handlePosition;
        }
    } else {
        nextGoPosition = handlePosition;
    }

    // no matter what the tether state is we need to check if the god object is colliding with an obstacle
    Vector2D godObjectPos;
    portENTER_CRITICAL(&m_obstacleMutex);
    if (m_tethered && m_tetherState == Outer && m_tetherStrategy == Exploration){
        // pausing the game means that the god object position doesn't update.
        godObjectPos = m_position;
    } else {
        // this is the default case
        godObjectPos = checkCollisions(nextGoPosition, m_position);
    }
    if (m_tethered && m_processingObstacleCollision && m_tetherState == Outer && m_tetherStrategy != MaxSpeed) {
        // for the Exploration and Leash mode the tether state can't be outer once the god object collides
        // (otherwise the wall force will be weaker when the handle moves further into the wall)
        m_tetherState = Active;
    }

    // check if collision with a passable obstacle or a haptic guide is present
    if (m_tethered && m_processingObstacleCollision && m_tetherState == Active) {
        m_processingObstacleCollision = false;
        nextGoPosition = m_position + (m_movementDirection.normalize() * movementStepLength * c_railsTetherFactor);
        auto pos = checkCollisions(nextGoPosition, m_position);
        // if the handle is already past the obstacle (no more collision present) then the god object jumps to its position
        if (!m_processingObstacleCollision) {
            m_position = pos;
        } else {
            m_position = godObjectPos;
        }
    } else {
        m_position = godObjectPos;
    }

    //m_position = godObjectPos;
    if (m_tethered && m_tetherState == Outer && !isTweening && m_tetherStrategy != MaxSpeed)
    {
        m_tetherPosition = checkCollisions(handlePosition, m_tetherPosition);
    } else {
        m_tetherPosition = handlePosition;
    }
    portEXIT_CRITICAL(&m_obstacleMutex);

    m_doneColliding = lastState && !m_processingObstacleCollision;

    if (!m_tethered) {
        if (m_processingObstacleCollision)
        {
            renderForce(getCollisionForce(m_position, handlePosition), Vector2D(0,0));
        }
        return m_processingObstacleCollision;
    } else {
        // newCollision is only important for the pock
        bool newCollision = lastNumCollisions < m_numCollisions;
        return processTetheringForce(handlePosition, newCollision);
    }
}

bool GodObject::moveOnGraph(Vector2D handlePosition, bool isTweening)
{
    // the forward kinematics return NaN for invalid encoder values; once in the
    // walk this would stick to the graph position forever
    if (isnan(handlePosition.x) || isnan(handlePosition.y))
    {
        return m_activeGraph != nullptr;
    }

    portENTER_CRITICAL(&m_obstacleMutex);

    if (m_activeGraph == nullptr && !isTweening)
    {
        for (auto& graph : m_graphs)
        {
            HapticGraph::Position entry;
            if (graph.second->enabled() && graph.second->findEntry(handlePosition, entry))
            {
                enterGraph(graph.first, graph.second, entry, handlePosition);
                break;
            }
        }
    }

    if (m_activeGraph == nullptr)
    {
        portEXIT_CRITICAL(&m_obstacleMutex);
        return false;
    }

    auto lastEdge = m_graphPosition.edge;
    m_activeGraph->walk(m_graphPosition, handlePosition);
    m_position = HapticGraph::pointAt(m_graphPosition);
    m_tetherPosition = handlePosition;

    auto error = m_position - handlePosition;
    // the sinks only change the force, not how far the handle is from the graph
    auto forceError = error + m_activeGraph->sinkOffset(m_graphPosition);
    // switching ways can make the error jump (no derivative kick), and the integral
    // points across the previous way, which can be along the new one
    if (isTweening || m_graphPosition.edge != lastEdge)
    {
        m_activeGraph->resetForce(forceError);
    }

    if (isTweening)
    {
        // no force while the transition is in control
    }
    else if (m_activeGraph->isBreakingAway(error))
    {
        // the user overpowered the motors; pulling the handle back from here would only slam it into the way
        leaveGraph();
        m_position = handlePosition;
        m_tetherPosition = handlePosition;
        portEXIT_CRITICAL(&m_obstacleMutex);
        return false;
    }
    else
    {
        // the same spring damper as the walls and the freeze: the graph's own P, but at most the stiffness of the
        // contact (calibrated per handle, 0xAD), velocity damping, the passivity controller and the cap of the
        // spring. Its D was a difference per frame and the graph oscillated with it, its I stays.
        const double graphStiffness = m_activeGraph->stiffness();
        const double stiffness = graphStiffness < m_stiffness ? graphStiffness : m_stiffness;
        const double damping = m_damping;
        const auto maxDepth = stiffness > 0 ? c_maxSpringForce / stiffness : INFINITY;
        const auto anchor = handlePosition + forceError;
        auto force = ContactForce::hold(anchor, handlePosition, m_handleVelocity, stiffness, damping, maxDepth);
        m_inContact = true;
        force = m_passivity.update(force, handlePosition, m_handleVelocity,
            ContactForce::springEnergy(forceError.length(), stiffness, maxDepth), m_dt);
        force = force + m_activeGraph->integralForce(forceError);
        auto engagedMs = millis() - m_graphEnteredAt;
        if (engagedMs < c_graphEngageMs)
        {
            force = force * (static_cast<double>(engagedMs) / c_graphEngageMs);
        }
        renderForce(force, Vector2D(0, 0));
    }

    portEXIT_CRITICAL(&m_obstacleMutex);
    return true;
}

void GodObject::enterGraph(uint16_t id, HapticGraph* graph, HapticGraph::Position position, Vector2D handlePosition)
{
    m_activeGraph = graph;
    m_activeGraphId = id;
    m_graphPosition = position;
    m_graphEnteredAt = millis();
    m_graphStateChanged = true;
    m_processingObstacleCollision = false;
    m_doneColliding = false;
    m_tetherState = Inner;
    graph->resetForce(HapticGraph::pointAt(position) - handlePosition);
}

void GodObject::leaveGraph()
{
    m_activeGraph = nullptr;
    m_graphStateChanged = true;
}

Vector2D GodObject::getCollisionForce(Vector2D godObjectPosition, Vector2D handlePosition, bool wall){
    // spring damper between the virtual object and the handle
    // the virtual object can either be a) the godobject or b) the tether
    const double stiffness = m_stiffness;
    const double damping = m_damping;
    const auto maxDepth = stiffness > 0 ? c_maxSpringForce / stiffness : INFINITY;
    const auto error = godObjectPosition - handlePosition;
    const auto depth = error.length();
    const auto force = wall ?
        ContactForce::wall(godObjectPosition, handlePosition, m_handleVelocity, stiffness, damping, maxDepth) :
        ContactForce::hold(godObjectPosition, handlePosition, m_handleVelocity, stiffness, damping, maxDepth);
    m_inContact = true;
    const auto passive = m_passivity.update(force, handlePosition, m_handleVelocity,
        ContactForce::springEnergy(depth, stiffness, maxDepth), m_dt);
    if (wall && depth > 1e-9)
    {
        // the added damping must not pull the handle into the wall either
        return ContactForce::pushOnly(passive, error * (1 / depth));
    }
    return passive;
}

void GodObject::setHandleVelocity(Vector2D velocity, double dt)
{
    m_handleVelocity = velocity;
    m_dt = dt;
}

void GodObject::setContactParameters(float stiffness, float damping, float maxAddedDamping)
{
    // the comparisons fail for NaN, which also means default
    m_stiffness = stiffness >= 0 ? stiffness : forcePidFactor[m_pantoIndex][0];
    m_damping = damping >= 0 ? damping : forceDamping[m_pantoIndex];
    m_maxAddedDamping = maxAddedDamping >= 0 ? maxAddedDamping : -1;
    m_passivity.setMaxDamping(m_maxAddedDamping);
}

double GodObject::addedDamping() const
{
    return m_inContact ? m_passivity.addedDamping() : 0;
}

bool GodObject::inContact() const
{
    return m_inContact;
}

float GodObject::contactStiffness() const
{
    return m_stiffness;
}

float GodObject::contactDamping() const
{
    return m_damping;
}

float GodObject::maxAddedDamping() const
{
    return m_maxAddedDamping;
}

void GodObject::setPosition(Vector2D position)
{
    m_position = position;
}

void GodObject::endFrame()
{
    if (!m_inContact)
    {
        m_passivity.reset();
    }
    m_inContact = false;
}

Vector2D GodObject::getTetherForce(Vector2D error){
    auto force = error * forcePidFactor[m_pantoIndex][0] + (error - m_lastErrorTether) * forcePidFactor[m_pantoIndex][2];
    m_lastErrorTether = error;
    return force;
}

void GodObject::renderForce(Vector2D collisionForce, Vector2D tetherForce) {
    m_activeForce = collisionForce + tetherForce;
}

bool GodObject::processTetheringForce(Vector2D handlePosition, bool newCollision) {
    // returns if force is active or handle is freely moving
    if (m_tetherState==Outer && m_tetherStrategy!=MaxSpeed) {
        // for the 2 tether strategies where the god object is pulled on a virtual leash towards the tether position
        auto error = m_movementDirection.normalize() * c_tetherForcePullingBack;
        auto tetherForce = getTetherForce(error); //TODO: if we had a collision previously in Active state and moved from there into Outer state then the rendered force should be the sum of the previous force and the collision force
        if (m_processingObstacleCollision) {
            // think about adding a second pock here as well
            renderForce(getCollisionForce(m_tetherPosition, handlePosition), tetherForce);
        } else {
            // weak constant force pulling the tether back to the god object
            renderForce(Vector2D(0,0), tetherForce);
        }
        return true;
    } else {
        auto movementLength = (m_tetherPosition - m_position).length();
        auto error = m_movementDirection.normalize() * (m_tetherInnerRadius - movementLength);
        if (newCollision && m_tetherPockEnabled) {
            // weak constant force pushing the handle into the the wall so that the user gets force feedback at their fingertip
            error = m_movementDirection.normalize() * c_tetherPockDistance; // this can't work because we include the last tether error
        }
        auto tetherForce = getTetherForce(error);

        if (m_processingObstacleCollision) {
            // god object collision
            renderForce(getCollisionForce(m_position, handlePosition), tetherForce);
            return true;
        } else {
            if (!m_doneColliding) {
                // regular tether force active that pushes the handle back to the inner tether radius

                renderForce(Vector2D(0,0), tetherForce);
            }
            return !m_doneColliding;
        }
    }
    return false;
}

Vector2D GodObject::checkCollisions(Vector2D targetPoint, Vector2D currentPosition)
{
    /*
    Collision detection works in 3 stages:
    1. Select collision candidates using a 2D lookup table. Every cell in that table contains the edges that go through it. That's why only particular edges have to be checked for collisions.
    2. The actual collision detection.
    3. If a collision is detected calculate the new god object position.

    If a collision is detected the collision detection is repeated with the new target position. This way we can check if the new position is accessible at all or not.

    Added by Julius on 30.09.20
    For more information check Lukas Wagners MT (section 4.3.1): https://www.dropbox.com/home/2018%20CHI%20Dueling%20Pantographs/Layer%202%20Firmware%20(Lukas%20Wagner)?preview=2019_09_07+ESP+Firmware+for+God+Haptic+Objects+%3D+Masterarbeit+(Lukas+Wagner).pdf
    */

    if (currentPosition == targetPoint)
    {
        return targetPoint;
    }
    // 1. select collision candidates
    m_possibleCollisions->clear();
    m_hashtable.getPossibleCollisions(
        Edge(currentPosition, targetPoint), m_possibleCollisions);
    if (m_possibleCollisions->empty())
    {
        return targetPoint;
    }

    bool foundCollision;
    u_short numCollisions = 0;
    // 2. check if collisions are present between 2 vectors
    // first vector goes from god object to handle and the
    // second vector is the potential collision edge
    do
    {
        // result vars
        foundCollision = false;
        double shortestMovementRatio = 0;
        Vector2D closestEdgeFirst;
        Vector2D closestEdgeFirstMinusSecond;

        // direction of movement: value is constant for loop
        const auto posMinusTarget = currentPosition - targetPoint;

        if (posMinusTarget == Vector2D(0, 0))
        {
            return targetPoint;
        }

        for (auto&& edgeIdx : *m_possibleCollisions)
        {
            auto indexedEdge = m_hashtable.getActiveIndexedEdge(edgeIdx);
            auto edge = indexedEdge.m_obstacle->getEdge(indexedEdge.m_index);
            auto edgeFirst = edge.m_first;
            auto firstMinusPos = edgeFirst - currentPosition;
            auto firstMinusSecond = edgeFirst - edge.m_second;
            auto divisor =
                Vector2D::determinant(firstMinusSecond, posMinusTarget);

            auto movementRatio =
                -Vector2D::determinant(firstMinusSecond, firstMinusPos) /
                divisor;
            if (movementRatio < 0 || movementRatio > 1)
            {
                continue;
            }

            auto edgeRatio =
                Vector2D::determinant(firstMinusPos, posMinusTarget) / divisor;
            if (edgeRatio < 0 || edgeRatio > 1)
            {
                continue;
            }

            // we have a collision!
            if (!foundCollision || movementRatio < shortestMovementRatio) // I think the second condition never gets called because the movementRatio loop
            // would already continue if the movementRatio was below 0 (which is the shortestMovementRatio)
            {
                // if a collision with a passable object is detected (e.g. a haptic rail) and the handle is not within the bounds of the colliding object,
                // discard the collision and continue
                auto ob = indexedEdge.m_obstacle;
                if (ob->passable && !ob->contains(targetPoint))
                {
                    continue;
                }
                foundCollision = true;
                if (!ob->passable){
                    numCollisions++;
                }
                shortestMovementRatio = movementRatio;
                closestEdgeFirst = edgeFirst;
                closestEdgeFirstMinusSecond = firstMinusSecond;
            }
        }

        // calculate new god object position
        if (foundCollision)
        {
            m_processingObstacleCollision = true;

            // god object slides along the colliding edge according to the handle movement but with tethered speed

            if (m_tethered) {
                // if the movement is tethered the targetPoint can not be further away from the current position than the outer tether radius
                const Vector2D movementVector = targetPoint - currentPosition;
                double movementLength = min(m_tetherOuterRadius, movementVector.length());
                targetPoint = currentPosition + (movementVector.normalize() * movementLength);
            }

            auto perpendicular = Vector2D(
                -closestEdgeFirstMinusSecond.y,
                closestEdgeFirstMinusSecond.x);
            auto resolveRatio =
                -Vector2D::determinant(
                    closestEdgeFirstMinusSecond,
                    closestEdgeFirst - targetPoint) /
                Vector2D::determinant(
                    closestEdgeFirstMinusSecond,
                    perpendicular);
            auto resolveVec = perpendicular * resolveRatio;
            auto resolveLength = resolveVec.length();
            // c_resolveDistance is super small --> we need to add a tiny padding between the godobject and the edge so that it's not getting stuck in the edge
            targetPoint = targetPoint - (resolveVec * ((resolveLength + c_resolveDistance) / resolveLength));


            // check for the new point if there is another collision with any other edge
            m_possibleCollisions->clear();
            m_hashtable.getPossibleCollisions(
                Edge(currentPosition, targetPoint), m_possibleCollisions);
        }
        // there can be multiple collisions, that's why we have to loop as well over the other possible collisions
    } while (foundCollision);
    m_numCollisions = numCollisions;
    return targetPoint;
}

void GodObject::createObstacle(uint16_t id, std::vector<Vector2D> points, bool passable)
{
    portENTER_CRITICAL(&m_obstacleMutex);

    auto it = m_obstacles.find(id);
    if (it != m_obstacles.end()) {
        delete it->second;
        m_obstacles.erase(it);
    }

    auto ob = new Obstacle(points, passable);
    m_obstacles.emplace(id, ob);

    portEXIT_CRITICAL(&m_obstacleMutex);
}

void GodObject::createRail(uint16_t id, std::vector<Vector2D> points, double displacement)
{
    portENTER_CRITICAL(&m_obstacleMutex);

    auto it = m_obstacles.find(id);
    if (it != m_obstacles.end()) {
        delete it->second;
        m_obstacles.erase(it);
    }

    Rail* rail = new Rail(points, displacement);
    m_obstacles.emplace(id, rail);

    portEXIT_CRITICAL(&m_obstacleMutex);
}

void GodObject::addToObstacle(uint16_t id, std::vector<Vector2D> points)
{
    auto it = m_obstacles.find(id);
    if (it != m_obstacles.end())
    {
        portENTER_CRITICAL(&m_obstacleMutex);
        m_obstacles.at(id)->add(points);
        portEXIT_CRITICAL(&m_obstacleMutex);
    }
}

void GodObject::removeObstacle(uint16_t id)
{
    enableObstacle(id, false);
    m_actionQueue.push_back(new GodObjectAction(GO_REMOVE_OBSTACLE, id));

}

void GodObject::enableObstacle(uint16_t id, bool enable)
{
    auto it = m_obstacles.find(id);
    if (it != m_obstacles.end())
    {
        portENTER_CRITICAL(&m_obstacleMutex);
        if (enable != it->second->enabled())
        {
            auto edges = it->second->getIndexedEdges();
            const auto action = enable ? HT_ENABLE_EDGE : HT_DISABLE_EDGE;
            for (auto& edge : edges)
            {
                if(enable){
                    uint16_t idx = m_hashtable.putIndexedEdge(edge);
                    m_hashtable.getActiveIndexedEdge(idx).getEdge();
                    m_actionQueue.push_back(new GodObjectAction(
                        action,
                        idx));
                } else {
                    m_hashtable.remove(&edge);
                }
            }
        }
        it->second->enable(enable);
        portEXIT_CRITICAL(&m_obstacleMutex);
    }
}

void GodObject::createGraph(uint16_t id, double captureRadius, double junctionRadius, double breakawayDistance, double p, double i, double d)
{
    // negative or NaN gains (the comparison fails for NaN): use the same gains as the walls
    auto graph = new HapticGraph(
        captureRadius,
        junctionRadius,
        breakawayDistance,
        p >= 0 ? p : forcePidFactor[m_pantoIndex][0],
        i >= 0 ? i : forcePidFactor[m_pantoIndex][1],
        d >= 0 ? d : forcePidFactor[m_pantoIndex][2]);

    portENTER_CRITICAL(&m_obstacleMutex);

    auto it = m_graphs.find(id);
    if (it != m_graphs.end())
    {
        if (m_activeGraph == it->second)
        {
            leaveGraph();
        }
        delete it->second;
        m_graphs.erase(it);
    }
    m_graphs.emplace(id, graph);

    portEXIT_CRITICAL(&m_obstacleMutex);
}

void GodObject::addGraphNodes(uint16_t id, const std::vector<HapticGraph::NodeData>& nodes)
{
    portENTER_CRITICAL(&m_obstacleMutex);
    auto it = m_graphs.find(id);
    if (it != m_graphs.end())
    {
        for (auto& node : nodes)
        {
            it->second->addNode(node);
        }
    }
    portEXIT_CRITICAL(&m_obstacleMutex);
}

bool GodObject::addGraphEdges(uint16_t id, const std::vector<std::pair<uint16_t, uint16_t>>& edges)
{
    bool success = true;
    portENTER_CRITICAL(&m_obstacleMutex);
    auto it = m_graphs.find(id);
    if (it == m_graphs.end())
    {
        success = false;
    }
    else
    {
        for (auto& edge : edges)
        {
            success = it->second->addEdge(edge.first, edge.second) && success;
        }
    }
    portEXIT_CRITICAL(&m_obstacleMutex);
    return success;
}

void GodObject::removeGraph(uint16_t id)
{
    portENTER_CRITICAL(&m_obstacleMutex);
    auto it = m_graphs.find(id);
    if (it != m_graphs.end())
    {
        if (m_activeGraph == it->second)
        {
            leaveGraph();
        }
        delete it->second;
        m_graphs.erase(it);
    }
    portEXIT_CRITICAL(&m_obstacleMutex);
}

void GodObject::setGraphSinks(uint16_t id, double radius, double depth)
{
    portENTER_CRITICAL(&m_obstacleMutex);
    auto it = m_graphs.find(id);
    if (it != m_graphs.end())
    {
        it->second->setSinks(radius, depth);
    }
    portEXIT_CRITICAL(&m_obstacleMutex);
}

void GodObject::enableGraph(uint16_t id, bool enable)
{
    portENTER_CRITICAL(&m_obstacleMutex);
    auto it = m_graphs.find(id);
    if (it != m_graphs.end())
    {
        it->second->enable(enable);
        if (!enable && m_activeGraph == it->second)
        {
            leaveGraph();
        }
    }
    portEXIT_CRITICAL(&m_obstacleMutex);
}

bool GodObject::consumeGraphStateChange()
{
    portENTER_CRITICAL(&m_obstacleMutex);
    auto changed = m_graphStateChanged;
    m_graphStateChanged = false;
    portEXIT_CRITICAL(&m_obstacleMutex);
    return changed;
}

bool GodObject::isOnGraph()
{
    return m_activeGraph != nullptr;
}

uint16_t GodObject::getActiveGraphId()
{
    return m_activeGraphId;
}

Vector2D GodObject::getPosition()
{
    return m_position;
}

Vector2D GodObject::getActiveForce()
{
    return m_activeForce;
}

bool GodObject::getProcessingObstacleCollision()
{
    return m_processingObstacleCollision;
}

bool GodObject::getDoneColliding()
{
    return m_doneColliding;
}

bool GodObject::tethered()
{
    return m_tethered;
}

void GodObject::setSpeedControl(bool active, double tetherFactor, double innerTetherRadius, double outerTetherRadius, OutOfTetherStrategy strategy, bool pockEnabled)
{
    m_tethered = active;
    m_tetherFactor = tetherFactor;
    m_tetherInnerRadius = innerTetherRadius;
    m_tetherOuterRadius = outerTetherRadius;
    m_tetherStrategy = strategy;
    m_tetherPockEnabled = pockEnabled;
}

void GodObject::reset()
{
    portENTER_CRITICAL(&m_obstacleMutex);

    // Delete all obstacles
    for (auto it = m_obstacles.begin(); it != m_obstacles.end(); ++it) {
        delete it->second;
    }
    m_obstacles.clear();

    // Delete all graphs
    for (auto it = m_graphs.begin(); it != m_graphs.end(); ++it) {
        delete it->second;
    }
    m_graphs.clear();
    m_activeGraph = nullptr;
    m_graphStateChanged = false;

    // Clear queues and states
    m_actionQueue.clear();
    m_possibleCollisions->clear();
    m_processingObstacleCollision = false;
    m_doneColliding = false;
    m_tethered = false;
    m_tetherState = Inner;

    // Reset hashtable
    m_hashtable.reset();

    portEXIT_CRITICAL(&m_obstacleMutex);
}
