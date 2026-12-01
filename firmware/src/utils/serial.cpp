#include "utils/serial.hpp"

#include <vector>

#include "hardware/calibration.hpp"
#include "hardware/panto.hpp"
#include "physics/pantoPhysics.hpp"
#include "utils/vector.hpp"

bool DPSerial::s_rxBufferCritical = false;
Header DPSerial::s_header = Header();
uint8_t DPSerial::s_debugLogBuffer[c_debugLogBufferSize];
std::queue<std::string> DPSerial::s_debugLogQueue;
portMUX_TYPE DPSerial::s_serialMutex = portMUX_INITIALIZER_UNLOCKED;
ReceiveState DPSerial::s_receiveState = NONE;
uint8_t DPSerial::s_expectedPacketId = 1;
bool DPSerial::s_connected = false;
unsigned long DPSerial::s_lastHeartbeatTime = 0;
uint16_t DPSerial::s_unacknowledgedHeartbeats = 0;
std::map<MessageType, ReceiveHandler>
    DPSerial::s_receiveHandlers = {
        {SYNC_ACK, DPSerial::receiveSyncAck},
        {HEARTBEAT_ACK, DPSerial::receiveHearbeatAck},
        {MOTOR, DPSerial::receiveMotor},
        {PID, DPSerial::receivePID},
        {SPEED, DPSerial::receiveSpeed},
        {CREATE_OBSTACLE, DPSerial::receiveCreateObstacle},
        {ADD_TO_OBSTACLE, DPSerial::receiveAddToObstacle},
        {REMOVE_OBSTACLE, DPSerial::receiveRemoveObstacle},
        {ENABLE_OBSTACLE, DPSerial::receiveEnableObstacle},
        {DISABLE_OBSTACLE, DPSerial::receiveDisableObstacle},
        {CALIBRATE_PANTO, DPSerial::receiveCalibrationRequest},
        {DUMP_HASHTABLE, DPSerial::receiveDumpHashtable},
        {CREATE_PASSABLE_OBSTACLE, DPSerial::receiveCreatePassableObstacle},
        {CREATE_RAIL, DPSerial::receiveCreateRail},
        {FREEZE, DPSerial::receiveFreeze},
        {FREE, DPSerial::receiveFree},
        {SPEED_CONTROL, DPSerial::receiveSpeedControl},
        {CALIBRATE_PID, DPSerial::receiveCalibratePid},
        {CONTACT_PARAMETERS, DPSerial::receiveContactParameters},
        {CALIBRATE_CONTACT, DPSerial::receiveCalibrateContact},
        {HOME, DPSerial::receiveHome},
        {GO_HOME, DPSerial::receiveGoHome},
        {CREATE_GRAPH, DPSerial::receiveCreateGraph},
        {ADD_GRAPH_NODES, DPSerial::receiveAddGraphNodes},
        {ADD_GRAPH_EDGES, DPSerial::receiveAddGraphEdges},
        {REMOVE_GRAPH, DPSerial::receiveRemoveGraph},
        {ENABLE_GRAPH, DPSerial::receiveEnableGraph},
        {DISABLE_GRAPH, DPSerial::receiveDisableGraph},
        {SET_GRAPH_SINKS, DPSerial::receiveSetGraphSinks}};

// === private ===

// send helper

void DPSerial::sendUInt8(uint8_t data)
{
    Serial.write(data);
}

void DPSerial::sendInt16(int16_t data)
{
    Serial.write(static_cast<uint8_t>(data >> 8));
    Serial.write(static_cast<uint8_t>(data & 255));
}

void DPSerial::sendUInt16(uint16_t data)
{
    sendInt16(reinterpret_cast<int16_t &>(data));
}

void DPSerial::sendInt32(int32_t data)
{
    Serial.write(static_cast<uint8_t>(data >> 24));
    Serial.write(static_cast<uint8_t>((data >> 16) & 255));
    Serial.write(static_cast<uint8_t>((data >> 8) & 255));
    Serial.write(static_cast<uint8_t>(data & 255));
}

void DPSerial::sendUInt32(uint32_t data)
{
    sendInt32(reinterpret_cast<int32_t &>(data));
}

void DPSerial::sendFloat(float data)
{
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstrict-aliasing"
    sendInt32(reinterpret_cast<int32_t &>(data));
#pragma GCC diagnostic pop
}

void DPSerial::sendMessageType(MessageType data)
{
    Serial.write(data);
}

void DPSerial::sendMagicNumber()
{
    for (auto i = 0; i < c_magicNumberSize; ++i)
    {
        sendUInt8(c_magicNumber[i]);
    }
};

void DPSerial::sendHeader(MessageType messageType, uint16_t payloadSize)
{
    sendMessageType(messageType);
    sendUInt8(0); // no panto -> fw tracked packages
    sendUInt16(payloadSize);
};

// send

void DPSerial::sendSync()
{
    portENTER_CRITICAL(&s_serialMutex);
    sendMagicNumber();
    sendHeader(SYNC, 4);
    sendUInt32(c_revision);
    portEXIT_CRITICAL(&s_serialMutex);
};

void DPSerial::sendHeartbeat()
{
    portENTER_CRITICAL(&s_serialMutex);
    sendMagicNumber();
    sendHeader(HEARTBEAT, 0);
    s_unacknowledgedHeartbeats++;
    portEXIT_CRITICAL(&s_serialMutex);
};

void DPSerial::sendBufferCritical()
{
    portENTER_CRITICAL(&s_serialMutex);
    sendMagicNumber();
    sendHeader(BUFFER_CRITICAL, 0);
    portEXIT_CRITICAL(&s_serialMutex);
};

void DPSerial::sendBufferReady()
{
    portENTER_CRITICAL(&s_serialMutex);
    sendMagicNumber();
    sendHeader(BUFFER_READY, 0);
    portEXIT_CRITICAL(&s_serialMutex);
};

void DPSerial::sendPacketAck(uint8_t id)
{
    portENTER_CRITICAL(&s_serialMutex);
    sendMagicNumber();
    sendHeader(PACKET_ACK, 1);
    sendUInt8(id);
    portEXIT_CRITICAL(&s_serialMutex);
};

void DPSerial::sendInvalidPacketId(uint8_t expected, uint8_t received)
{
    portENTER_CRITICAL(&s_serialMutex);
    sendMagicNumber();
    sendHeader(INVALID_PACKET_ID, 2);
    sendUInt8(expected);
    sendUInt8(received);
    portEXIT_CRITICAL(&s_serialMutex);
};

void DPSerial::sendInvalidData()
{
    portENTER_CRITICAL(&s_serialMutex);
    sendMagicNumber();
    sendHeader(INVALID_DATA, 0);
    portEXIT_CRITICAL(&s_serialMutex);
};

// receive helper

uint8_t DPSerial::receiveUInt8()
{
    return static_cast<uint8_t>(Serial.read());
}

int16_t DPSerial::receiveInt16()
{
    return Serial.read() << 8 | Serial.read();
}

uint16_t DPSerial::receiveUInt16()
{
    auto temp = receiveInt16();
    return reinterpret_cast<uint16_t &>(temp);
}

int32_t DPSerial::receiveInt32()
{
    return Serial.read() << 24 | Serial.read() << 16 | Serial.read() << 8 | Serial.read();
}

uint32_t DPSerial::receiveUInt32()
{
    auto temp = receiveInt32();
    return reinterpret_cast<uint32_t &>(temp);
}

float DPSerial::receiveFloat()
{
    auto temp = receiveInt32();
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstrict-aliasing"
    return reinterpret_cast<float &>(temp);
#pragma GCC diagnostic pop
}

MessageType DPSerial::receiveMessageType()
{
    return static_cast<MessageType>(Serial.read());
}

void DPSerial::checkBuffer()
{
    const auto available = Serial.available();
    if (available > c_rxBufferCriticalThreshold && !s_rxBufferCritical)
    {
        s_rxBufferCritical = true;
        sendBufferCritical();
    }
    if (available < c_rxBufferReadyThreshold && s_rxBufferCritical)
    {
        s_rxBufferCritical = false;
        sendBufferReady();
    }
}

bool DPSerial::receiveMagicNumber()
{
    int magicNumberProgress = 0;

    bool invalidData = false;

    // as long as enough data is available to find the magic number
    while (Serial.available() >= c_magicNumberSize)
    {
        const uint8_t read = Serial.read();
        const uint8_t expected = c_magicNumber[magicNumberProgress];
        // does next byte fit expected by of magic number?
        if (read == expected)
        {
            // yes - increase index. If check complete, return true.
            if (++magicNumberProgress == c_magicNumberSize)
            {
                s_receiveState = FOUND_MAGIC;
                return true;
            }
        }
        else
        {
            // no - reset search progress
            // sendInstantDebugLog(
            //     "Error: expected %x, read %x. State might by faulty!",
            //     expected,
            //     read);
            invalidData = true;
            magicNumberProgress = 0;
        }
    }

    if (invalidData)
    {
        sendInvalidData();
    }

    // ran out of available data before finding complete number - return false
    return false;
};

bool DPSerial::receiveHeader()
{
    // make sure enough data is available
    if (Serial.available() < c_headerSize)
    {
        return false;
    }

    s_header.MessageType = receiveUInt8();
    s_header.PacketId = receiveUInt8();
    s_header.PayloadSize = receiveUInt16();
    s_receiveState = FOUND_HEADER;
    return true;
};

bool DPSerial::payloadReady()
{
    return Serial.available() >= s_header.PayloadSize;
};

// receive

void DPSerial::receiveSyncAck()
{
    s_connected = true;

    // Clear god object state
    for (auto& physics : pantoPhysics) {
        if (physics.godObject()) {
            physics.godObject()->reset();
        }
    }
};

void DPSerial::receiveHearbeatAck()
{
    s_unacknowledgedHeartbeats = 0;
};

void DPSerial::receiveMotor()
{
    const auto controlMethod = receiveUInt8();
    const auto pantoIndex = receiveUInt8();
    if (pantoIndex < pantoPhysics.size())
    {
        pantoPhysics[pantoIndex].cancelContactCalibration();
    }

    const auto target = Vector2D(receiveFloat(), receiveFloat());
    pantos[pantoIndex].setRotation(receiveFloat());
    const auto hasTarget = !isnan(target.x) && !isnan(target.y);
    if (controlMethod == 1)
    {
        pantos[pantoIndex].cancelMove();
        // this keeps the physics from overwriting the force
        pantos[pantoIndex].setInTransition(hasTarget);
        pantos[pantoIndex].setTarget(target, true);
    }
    else if (hasTarget)
    {
        pantos[pantoIndex].moveTo(target);
    }
    else
    {
        pantos[pantoIndex].cancelMove();
        pantos[pantoIndex].setTarget(target, false);
    }
};

void DPSerial::receivePID()
{
    auto motorIndex = receiveUInt8();

    for (auto i = 0; i < 3; ++i)
    {
        pidFactor[motorIndex][i] = receiveFloat();
    }
};

void DPSerial::receiveSpeed()
{
    auto pantoIndex = receiveUInt8(); //0 or 1
    auto speed = receiveFloat();
    pantos[pantoIndex].setSpeed(speed);
};

void DPSerial::receiveCreateObstacle()
{
    auto pantoIndex = receiveUInt8();
    auto id = receiveUInt16();

    auto vecCount = (s_header.PayloadSize - 1 - 2) / (4 * 2);

    std::vector<Vector2D> path;
    //path.reserve(vecCount);

    for (auto i = 0; i < vecCount; ++i)
    {
        receiveFloat(); receiveFloat();
        //path.emplace_back((double)receiveFloat(), (double)receiveFloat());
    }

    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].godObject()->createObstacle(id, path, false);
        }
    }
}

void DPSerial::receiveCreatePassableObstacle()
{
    auto pantoIndex = receiveUInt8();
    auto id = receiveUInt16();

    auto vecCount = (s_header.PayloadSize - 1 - 2) / (4 * 2);

    std::vector<Vector2D> path;
    //path.reserve(vecCount);

    for (auto i = 0; i < vecCount; ++i)
    {
        receiveFloat(); receiveFloat();
        //path.emplace_back((double)receiveFloat(), (double)receiveFloat());
    }

    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].godObject()->createObstacle(id, path, true);
        }
    }
}

void DPSerial::receiveCreateRail()
{
    auto pantoIndex = receiveUInt8();
    auto id = receiveUInt16();

    auto vecCount = (s_header.PayloadSize - 1 - 2) / (4 * 2);

    std::vector<Vector2D> path;
    path.reserve(vecCount);

    for (auto i = 0; i < vecCount; ++i)
    {
        path.emplace_back((double)receiveFloat(), (double)receiveFloat());
    }

    auto displacement = (double)receiveFloat();

    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].godObject()->createRail(id, path, displacement);
        }
    }
}

void DPSerial::receiveAddToObstacle()
{
    auto pantoIndex = receiveUInt8();
    auto id = receiveUInt16();

    auto vecCount = (s_header.PayloadSize - 1 - 2) / (4 * 2);

    std::vector<Vector2D> path;
    path.reserve(vecCount);

    for (auto i = 0; i < vecCount; ++i)
    {
        if(i == 0){ 
            path.emplace_back((double)receiveFloat(), (double)receiveFloat());
        }
    }

    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].godObject()->addToObstacle(id, path);
        }
    }
}

void DPSerial::receiveRemoveObstacle()
{
    auto pantoIndex = receiveUInt8();
    auto id = receiveUInt16();
    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].godObject()->removeObstacle(id);
        }
    }
}

void DPSerial::receiveEnableObstacle()
{
    auto pantoIndex = receiveUInt8();
    auto id = receiveUInt16();

    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].godObject()->enableObstacle(id);
        }
    }
}

void DPSerial::receiveDisableObstacle()
{
    auto pantoIndex = receiveUInt8();
    auto id = receiveUInt16();
    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].godObject()->enableObstacle(id, false);
        }
    }
}

void DPSerial::receiveFreeze()
{
    auto pantoIndex = receiveUInt8();
    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].cancelContactCalibration();
            const auto target = pantos[i].getPosition();
            pantos[i].cancelMove();
            pantos[i].setTarget(target, 0);
            pantos[i].setRotation(pantos[i].getRotation());
            pantos[i].setIsFrozen(true);
        }
    }
}

void DPSerial::receiveContactParameters()
{
    const auto pantoIndex = receiveUInt8();
    const auto stiffness = receiveFloat();
    const auto damping = receiveFloat();
    const auto maxAddedDamping = receiveFloat();
    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].cancelContactCalibration();
            const auto godObject = pantoPhysics[i].godObject();
            godObject->setContactParameters(stiffness, damping, maxAddedDamping);
            sendQueuedDebugLog(
                "Contact parameters of handle %i: stiffness %.3f, damping %.4f, max added damping %.4f (negative: default)",
                i, godObject->contactStiffness(), godObject->contactDamping(), godObject->maxAddedDamping());
        }
    }
}

void DPSerial::receiveCalibrateContact()
{
    const auto pantoIndex = receiveUInt8();
    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            sendQueuedDebugLog("Calibrating the contact of handle %i, this takes up to half a minute", i);
            pantoPhysics[i].calibrateContact();
        }
    }
}

void DPSerial::receiveHome()
{
    const auto pantoIndex = receiveUInt8();
    for (auto i = 0; i < pantoCount; ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            // the result is sent from the I/O loop once it has ended, see sendHomingResults
            sendQueuedDebugLog("Homing handle %i", i);
            pantos[i].home();
        }
    }
}

void DPSerial::receiveCalibratePid()
{
    const auto pantoIndex = receiveUInt8();
    for (auto i = 0; i < pantoCount; ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            sendQueuedDebugLog("Calibrating the PID of handle %i, this takes a few minutes", i);
            pantos[i].calibratePid();
        }
    }
}

void DPSerial::receiveFree()
{
    auto pantoIndex = receiveUInt8();
    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].cancelContactCalibration();
            pantos[i].cancelMove();
            pantos[i].setTarget(Vector2D(NAN, NAN), 0);
            pantos[i].setRotation(NAN);
            pantos[i].setIsFrozen(false);
        }
    }
}

void DPSerial::receiveSpeedControl()
{
    auto tethered = receiveUInt8(); //0 or 1
    auto tetherFactor = receiveFloat();
    auto tetherInnerRadius = receiveFloat();
    auto tetherOuterRadius = receiveFloat();
    auto tetherStrategy = receiveUInt8(); // 0 for MaxSpeed, 1 for Exploration, 2 for Leash
    OutOfTetherStrategy strategy;
    switch (tetherStrategy)
    {
    case 0:
        strategy = MaxSpeed;
        break;
    case 1:
        strategy = Exploration;
        break;
    case 2:
        strategy = Leash;
        break;
    default:
        break;
    }
    auto pockEnabled = receiveUInt8(); //0 or 1
    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        pantoPhysics[i].godObject()->setSpeedControl(tethered, tetherFactor, tetherInnerRadius, tetherOuterRadius, strategy, pockEnabled);
    }
}

void DPSerial::receiveCreateGraph()
{
    auto pantoIndex = receiveUInt8();
    auto id = receiveUInt16();
    auto captureRadius = receiveFloat();
    auto junctionRadius = receiveFloat();
    auto breakawayDistance = receiveFloat();
    auto p = receiveFloat();
    auto i = receiveFloat();
    auto d = receiveFloat();

    for (auto panto = 0; panto < pantoPhysics.size(); ++panto)
    {
        if (pantoIndex == 0xFF || panto == pantoIndex)
        {
            pantoPhysics[panto].godObject()->createGraph(id, captureRadius, junctionRadius, breakawayDistance, p, i, d);
        }
    }
}

void DPSerial::receiveAddGraphNodes()
{
    auto pantoIndex = receiveUInt8();
    auto id = receiveUInt16();

    auto nodeCount = (s_header.PayloadSize - 1 - 2) / (2 + 2 * 4 + 1);

    std::vector<HapticGraph::NodeData> nodes;
    nodes.reserve(nodeCount);

    for (auto i = 0; i < nodeCount; ++i)
    {
        auto nodeId = receiveUInt16();
        // separate statements: the evaluation order of function arguments is unspecified
        auto x = receiveFloat();
        auto y = receiveFloat();
        auto flags = receiveUInt8();
        nodes.push_back({nodeId, Vector2D(x, y), (flags & GRAPH_NODE_ENTRY) != 0});
    }

    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].godObject()->addGraphNodes(id, nodes);
        }
    }
}

void DPSerial::receiveAddGraphEdges()
{
    auto pantoIndex = receiveUInt8();
    auto id = receiveUInt16();

    auto edgeCount = (s_header.PayloadSize - 1 - 2) / (2 * 2);

    std::vector<std::pair<uint16_t, uint16_t>> edges;
    edges.reserve(edgeCount);

    for (auto i = 0; i < edgeCount; ++i)
    {
        auto firstId = receiveUInt16();
        auto secondId = receiveUInt16();
        edges.emplace_back(firstId, secondId);
    }

    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if ((pantoIndex == 0xFF || i == pantoIndex) &&
            !pantoPhysics[i].godObject()->addGraphEdges(id, edges))
        {
            sendQueuedDebugLog("Could not add all edges to graph %i", id);
        }
    }
}

void DPSerial::receiveRemoveGraph()
{
    auto pantoIndex = receiveUInt8();
    auto id = receiveUInt16();
    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].godObject()->removeGraph(id);
        }
    }
}

void DPSerial::receiveEnableGraph()
{
    auto pantoIndex = receiveUInt8();
    auto id = receiveUInt16();
    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].godObject()->enableGraph(id);
        }
    }
}

void DPSerial::receiveDisableGraph()
{
    auto pantoIndex = receiveUInt8();
    auto id = receiveUInt16();
    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].godObject()->enableGraph(id, false);
        }
    }
}

void DPSerial::receiveSetGraphSinks()
{
    auto pantoIndex = receiveUInt8();
    auto id = receiveUInt16();
    auto radius = receiveFloat();
    auto depth = receiveFloat();
    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].godObject()->setGraphSinks(id, radius, depth);
        }
    }
}

void DPSerial::receiveCalibrationRequest()
{
    DPSerial::sendInstantDebugLog("=== Calibration Request received ===");
    for (auto i = 0; i < pantoCount; ++i)
    {
        // the user holds the handles at home, the motors must not work against that. The readings jump when the
        // encoders are set.
        pantoPhysics[i].cancelContactCalibration();
        pantos[i].cancelMove();
        pantos[i].setTarget(Vector2D(NAN, NAN), 0);
        pantos[i].setRotation(NAN);
        pantos[i].setIsFrozen(false);
        pantos[i].calibratePanto();
    }
}

void DPSerial::receiveGoHome()
{
    const auto pantoIndex = receiveUInt8();
    for (auto i = 0; i < pantoCount; ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            // the end is reported with 0x93, see sendMoveResults
            pantoPhysics[i].cancelContactCalibration();
            pantos[i].setIsFrozen(false);
            pantos[i].goHome();
        }
    }
}

void DPSerial::receiveDumpHashtable()
{
    auto pantoIndex = receiveUInt8();
    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        if (pantoIndex == 0xFF || i == pantoIndex)
        {
            pantoPhysics[i].godObject()->dumpHashtable();
        }
    }
}

void DPSerial::receiveInvalid()
{
    sendQueuedDebugLog(
        "Received invalid message: [%02X, %02X, %04X] %",
        s_header.MessageType,
        s_header.PacketId,
        s_header.PayloadSize);
};

// === public ===

// setup

void DPSerial::init()
{
    Serial.flush();
    Serial.begin(c_baudRate);
    Serial.setRxBufferSize(c_rxBufferSize);
}

bool DPSerial::ensureConnection()
{
    if (!s_connected)
    {
        sendSync();
        // delay to avoid spamming sync messages
        delay(10);
        return false;
    }

    if (s_unacknowledgedHeartbeats > c_maxUnacklowledgedHeartbeats)
    {
        sendQueuedDebugLog("Disconnected due to too many unacklowledged heartbeats.");
        s_unacknowledgedHeartbeats = 0;
        s_connected = false;
        Serial.flush();
        delay(10);
        ESP.restart();
        return false;
    }

    if (millis() > s_lastHeartbeatTime + c_heartbeatIntervalMs || s_lastHeartbeatTime == 0)
    {
        sendHeartbeat();
        s_lastHeartbeatTime = millis();
    }

    return true;
}

// send

void DPSerial::sendPosition()
{
    portENTER_CRITICAL(&s_serialMutex);
    sendMagicNumber();
    sendHeader(POSITION, pantoCount * 5 * 4); // five values per panto, 4 bytes each

    for (auto i = 0; i < pantoCount; ++i)
    {
        const auto panto = pantos[i];
        const auto pos = panto.getPosition();
        sendFloat(pos.x);
        sendFloat(pos.y);
        sendFloat(panto.getRotation());
        auto goPos = pantoPhysics[i].godObject()->getPosition();
        sendFloat(goPos.x);
        sendFloat(goPos.y);
    }
    portEXIT_CRITICAL(&s_serialMutex);
};

void DPSerial::sendGraphStateChanges()
{
    for (auto i = 0; i < pantoCount; ++i)
    {
        auto godObject = pantoPhysics[i].godObject();
        if (!godObject->consumeGraphStateChange())
        {
            continue;
        }
        portENTER_CRITICAL(&s_serialMutex);
        sendMagicNumber();
        sendHeader(GRAPH_STATE, 4); // 1 for index, 1 for state, 2 for graph id
        sendUInt8(i);
        sendUInt8(godObject->isOnGraph() ? 1 : 0);
        sendUInt16(godObject->getActiveGraphId());
        portEXIT_CRITICAL(&s_serialMutex);
    }
}

void DPSerial::sendInstantDebugLog(const char *message, ...)
{
    portENTER_CRITICAL(&s_serialMutex);
    va_list args;
    va_start(args, message);
    uint16_t length = vsnprintf(reinterpret_cast<char *>(s_debugLogBuffer), c_debugLogBufferSize, message, args);
    va_end(args);
    length = constrain(length + 1, 0, c_debugLogBufferSize);
    sendMagicNumber();
    sendHeader(DEBUG_LOG, length);
    Serial.write(s_debugLogBuffer, length);
    portEXIT_CRITICAL(&s_serialMutex);
};

void DPSerial::sendQueuedDebugLog(const char *message, ...)
{
    portENTER_CRITICAL(&s_serialMutex);
    va_list args;
    va_start(args, message);
    uint16_t length = vsnprintf(reinterpret_cast<char *>(s_debugLogBuffer), c_debugLogBufferSize, message, args);
    va_end(args);
    length = constrain(length, 0, c_debugLogBufferSize);
    s_debugLogQueue.emplace(reinterpret_cast<char *>(s_debugLogBuffer), length);
    portEXIT_CRITICAL(&s_serialMutex);
};

void DPSerial::sendTransitionEnded(uint8_t panto, uint8_t result)
{
    // signal when tweening is over
    portENTER_CRITICAL(&s_serialMutex);
    sendMagicNumber();
    sendHeader(TRANSITION_ENDED, 2); // 1 for the panto index, 1 for the result
    sendUInt8(panto);
    sendUInt8(result);
    portEXIT_CRITICAL(&s_serialMutex);
};

void DPSerial::sendMoveResults()
{
    for (auto i = 0; i < pantoCount; ++i)
    {
        const auto result = pantos[i].consumeMoveResult();
        if (result == HandleMove::Idle)
        {
            continue;
        }
        if (result == HandleMove::Landed)
        {
            sendTransitionEnded(i, 0);
        }
        else if (result == HandleMove::TimedOut)
        {
            sendTransitionEnded(i, 1);
            sendQueuedDebugLog("Move of handle %i timed out, motors released", i);
        }
        else
        {
            sendTransitionEnded(i, 2);
            sendQueuedDebugLog("Handle %i got too far off the path of its move, motors released", i);
        }
    }
}

void DPSerial::sendPidCalibrationResults()
{
    for (auto i = 0; i < pantoCount; ++i)
    {
        PidTuner::Gains gains;
        double baselineScore;
        double score;
        int trials;
        const auto result = pantos[i].consumePidCalibrationResult(gains, baselineScore, score, trials);
        if (result == Panto::NoPidCalibrationResult)
        {
            continue;
        }
        if (result == Panto::PidCalibrated)
        {
            savePidCalibrationData(i, {0, static_cast<float>(gains.p), static_cast<float>(gains.i), static_cast<float>(gains.d)});
            sendQueuedDebugLog(
                "PID of handle %i calibrated and saved: P %.3f, I %.3f, D %.1f. Score %.3f -> %.3f in %i trials",
                i, gains.p, gains.i, gains.d, baselineScore, score, trials);
        }
        else if (result == Panto::PidCalibrationFailed)
        {
            sendQueuedDebugLog(
                "PID calibration of handle %i failed, kept P %.3f, I %.3f, D %.1f. Is it blocked, or are the current gains unstable?",
                i, gains.p, gains.i, gains.d);
        }
        else
        {
            sendQueuedDebugLog("PID calibration of handle %i canceled, kept the previous gains", i);
        }

        portENTER_CRITICAL(&s_serialMutex);
        sendMagicNumber();
        sendHeader(PID_CALIBRATION_ENDED, 14); // index, result, 3 floats
        sendUInt8(i);
        sendUInt8(result == Panto::PidCalibrated ? 0 : result == Panto::PidCalibrationFailed ? 1 : 2);
        sendFloat(gains.p);
        sendFloat(gains.i);
        sendFloat(gains.d);
        portEXIT_CRITICAL(&s_serialMutex);
    }
}

void DPSerial::sendHomingResults()
{
    for (auto i = 0; i < pantoCount; ++i)
    {
        Vector2D measured;
        float leftCorrection;
        float rightCorrection;
        const auto result = pantos[i].consumeHomingResult(measured, leftCorrection, rightCorrection);
        if (result == Panto::NoHomingResult)
        {
            continue;
        }
        if (result == Panto::Homed)
        {
            sendQueuedDebugLog(
                "Handle %i homed: zero position seen at (%.2f, %.2f), arm angles corrected by %.4f and %.4f rad",
                i, measured.x, measured.y, leftCorrection, rightCorrection);
        }
        else if (result == Panto::HomingFailed)
        {
            sendQueuedDebugLog(
                "Homing of handle %i failed, the encoders are as before. Is it near the gap, and the gap free?", i);
        }
        else
        {
            sendQueuedDebugLog("Homing of handle %i canceled, the encoders are as before", i);
        }
        sendHomingEnded(i, result == Panto::Homed ? 0 : result == Panto::HomingFailed ? 1 : 2);
    }
}

void DPSerial::sendHomingEnded(uint8_t panto, uint8_t result)
{
    portENTER_CRITICAL(&s_serialMutex);
    sendMagicNumber();
    sendHeader(HOMING_ENDED, 2); // 1 for the panto index, 1 for the result
    sendUInt8(panto);
    sendUInt8(result);
    portEXIT_CRITICAL(&s_serialMutex);
}

void DPSerial::sendContactCalibrationResults()
{
    for (auto i = 0; i < pantoPhysics.size(); ++i)
    {
        ContactTuner::Gains gains;
        uint8_t trials;
        const auto result = pantoPhysics[i].consumeContactCalibrationResult(gains, trials);
        if (result == PantoPhysics::NoContactCalibrationResult)
        {
            continue;
        }
        if (result == PantoPhysics::ContactCalibrated)
        {
            saveContactCalibrationData(i, {0, static_cast<float>(gains.stiffness), static_cast<float>(gains.damping)});
            sendQueuedDebugLog(
                "Contact of handle %i calibrated and saved: stiffness %.3f, damping %.5f, after %i levels",
                i, gains.stiffness, gains.damping, trials);
        }
        else if (result == PantoPhysics::ContactCalibrationFailed)
        {
            sendQueuedDebugLog(
                "Contact calibration of handle %i failed, even the softest level shakes. Kept stiffness %.3f, damping %.5f",
                i, gains.stiffness, gains.damping);
        }
        else
        {
            sendQueuedDebugLog("Contact calibration of handle %i canceled, kept the previous parameters", i);
        }

        portENTER_CRITICAL(&s_serialMutex);
        sendMagicNumber();
        sendHeader(CONTACT_CALIBRATION_ENDED, 10); // index, result, 2 floats
        sendUInt8(i);
        sendUInt8(result == PantoPhysics::ContactCalibrated ? 0 : result == PantoPhysics::ContactCalibrationFailed ? 1 : 2);
        sendFloat(gains.stiffness);
        sendFloat(gains.damping);
        portEXIT_CRITICAL(&s_serialMutex);
    }
}

void DPSerial::processDebugLogQueue()
{
    portENTER_CRITICAL(&s_serialMutex);
    // quick check to avoid loop if not necessary
    if (!s_debugLogQueue.empty())
    {
        for (auto i = 0; i < c_processedQueuedMessagesPerFrame; ++i)
        {
            if (!s_debugLogQueue.empty())
            {
                auto &msg = s_debugLogQueue.front();
                auto length = msg.length() + 1;
                sendMagicNumber();
                sendHeader(DEBUG_LOG, length);
                Serial.write(
                    reinterpret_cast<const uint8_t *>(msg.c_str()),
                    length);
                s_debugLogQueue.pop();
            }
        }
    }
    portEXIT_CRITICAL(&s_serialMutex);
}

void DPSerial::sendDebugData()
{
    const auto pos0 = pantos[0].getPosition();
    const auto pos1 = pantos[1].getPosition();
    portENTER_CRITICAL(&s_serialMutex);
    sendInstantDebugLog(
        "[ang/0] %+08.3f | %+08.3f | %+08.3f [ang/1] %+08.3f | %+08.3f | %+08.3f [pos/0] %+08.3f | %+08.3f | %+08.3f [pos/1] %+08.3f | %+08.3f | %+08.3f",
        degrees(pantos[0].getActuationAngle(0)),
        degrees(pantos[0].getActuationAngle(1)),
        degrees(pantos[0].getActuationAngle(2)),
        degrees(pantos[1].getActuationAngle(0)),
        degrees(pantos[1].getActuationAngle(1)),
        degrees(pantos[1].getActuationAngle(2)),
        pos0.x,
        pos0.y,
        degrees(pantos[0].getRotation()),
        pos1.x,
        pos1.y,
        degrees(pantos[1].getRotation()));
    portEXIT_CRITICAL(&s_serialMutex);
};

// receive

void DPSerial::receive()
{
    checkBuffer();

    if (s_receiveState == NONE && !receiveMagicNumber())
    {
        return;
    }

    if (s_receiveState == FOUND_MAGIC && !receiveHeader())
    {
        return;
    }

    if (s_receiveState == FOUND_HEADER && !payloadReady())
    {
        return;
    }

    if (!s_connected && s_header.MessageType != SYNC_ACK)
    {
        for (auto i = 0; i < s_header.PayloadSize; ++i)
        {
            Serial.read();
        }
        sendInstantDebugLog(
            "Not connected, ignoring [%X %i %i]",
            s_header.MessageType,
            s_header.PacketId,
            s_header.PayloadSize);
        return;
    }

    s_receiveState = NONE;

    if (s_header.PacketId > 0)
    {
        if (s_header.PacketId != s_expectedPacketId)
        {
            sendInvalidPacketId(s_expectedPacketId, s_header.PacketId);
            // drop the payload, coordinates in it could otherwise be read as a magic number
            for (auto i = 0; i < s_header.PayloadSize; ++i)
            {
                Serial.read();
            }
            return;
        }

        sendPacketAck(s_header.PacketId);
        s_expectedPacketId++;
        if (s_expectedPacketId == 0)
        {
            s_expectedPacketId++;
        }
    }

    auto handler = s_receiveHandlers.find((MessageType)(s_header.MessageType));

    if (handler == s_receiveHandlers.end())
    {
        receiveInvalid();
    }
    else
    {
        handler->second();
    }
};
