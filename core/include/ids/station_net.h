// IDS Engine - driver-station protocol for shared sessions (several driver stations, one world).
//
// A host (`ids_headless --serve` with a shared lesson) simulates the whole world: every trainee
// vehicle (soft body), AI traffic and pedestrians, scoring and recording. Each driver station
// (`ids_viewer --join HOST --slot N`) reads its own wheel and pedals, sends them to the host, and
// draws the world from the host's snapshots. Station N talks to UDP port base+N (9100+N by
// default), the same port the instructor station uses for that slot.
//
//   station -> host   "join"                       text; JSON reply with the slot and lesson ids
//   station -> host   StationInputPacket ("IDSI")  100 Hz (each frame); renews the join
//   host -> station   WorldSnapshotHeader ("IDSW") + traffic + pedestrians, every tick
//   host -> station   VehicleStatePacket ("IDSB") + node positions + wheels, one per trainee vehicle, every tick
//   station -> host   "log <from>", "info", ...    the usual text commands (replies are JSON)
//
// All binary packets are little-endian and packed. Inputs are applied at the host's next 10 ms
// tick and recorded there, so a shared session replays exactly whatever the network timing was.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>
#include "ids/input.h"
#include "ids/net.h"
#include "ids/traffic.h"

namespace ids {

class Session;
struct TelemetryPacketV1;

#pragma pack(push, 1)
struct StationInputPacket {
    char magic[4];               // "IDSI"
    std::uint32_t sequence;
    std::uint32_t generation;    // host session generation the station last saw
    float steeringWheelDeg, throttle, brake, clutch, handbrake;
    std::int8_t gear;
    char autoSelector;           // 'P','R','N','D' or 0
    std::uint16_t buttons;       // bit 0 shift up, 1 shift down, 2 ignition, 3 starter, 4 indicator L, 5 indicator R,
                                 // 6 horn, 7 hazard, 8 seatbelt, 9 mirror L, 10 mirror R, 11 mirror centre, 12 headlights,
                                 // 13 high beam, 14 fog lights
    std::uint8_t wipers;         // 0 off, 1 intermittent, 2 normal, 3 fast
    std::uint8_t lights2;        // bit 0 blackout lighting, bit 1 night-vision device (was padding: older stations send 0),
                                 // bits 2-3 four-wheel-drive selector + 1 (0 = no selector), bit 4 rear diff lock switch
};

struct WorldSnapshotHeader {
    char magic[4];               // "IDSW"
    std::uint32_t sequence;
    std::uint32_t generation;
    std::uint32_t tick;
    float time;
    std::uint32_t status;        // bit 0 paused, 1 e-stop, 2 all finished, 3-4 signal mode (0 auto, 1 off, 2 flashing)
    std::uint8_t slot;           // the receiving station's slot
    std::uint8_t slots;
    std::uint16_t vehicles;      // AI vehicle records that follow
    std::uint16_t pedestrians;   // pedestrian records after those
    // driving conditions (environment.h), so stations draw the host's weather and light
    float timeOfDay, rain, fogM, hazeM, wetness, waterFilmMm;
    std::uint16_t dayOfYear;
    std::uint8_t envFlags;       // bit 0 street lights enabled, bit 1 AI traffic headlights on
    std::uint8_t moon;           // moonlight 0..255 (Environment::moonlight; was padding)
};

struct SnapshotVehicle {         // 28 bytes
    std::uint16_t id;
    std::uint8_t kind;           // 0 car, 1 minibus, 2 tricycle, 3 truck, 4 articulated truck
    std::uint8_t flags;          // bit 0 crashed, bit 1 braking, bits 4-7 colour
    float x, y, z, yaw, speed;
    float trailerYaw;            // articulated truck: semi-trailer heading (rad)
};

struct SnapshotPedestrian {      // 20 bytes
    std::uint16_t id;
    std::uint8_t state;          // 0 walk, 1 wait, 2 cross, 3 down
    std::uint8_t colour;
    float x, y, z, yaw;
};

struct VehicleStatePacketHeader {
    char magic[4];               // "IDSB"
    std::uint32_t sequence;
    std::uint32_t generation;
    std::uint8_t slot;           // which trainee vehicle this describes
    std::uint8_t wheels;
    std::uint16_t nodes;
    std::uint32_t flags;         // bit 0 finished, 1 passed, 2 input fault, 3 ignition, 4 engine running, 5 spring brakes,
                                 // 6 low air, 7 ABS fault, 8 oil warning, 9 overheat, 10 handbrake, 11 seatbelt,
                                 // 12 indicator L, 13 indicator R, 14 hazard,
                                 // 15 trailer coupled, 16 trailer lines connected, 17 trailer parking brake, 18 trailer dropped
                                 // 19 headlights, 20 high beam, 21 fog lights, 22-23 wipers, 24 horn, 25 driving test (hide score),
                                 // 26 blackout lighting, 27 night-vision device
    float score, passMark, payloadKg, airPressureBar;
    char autoMode;
    std::uint8_t surface;
    std::uint8_t legs;           // trailer landing legs 0 (up) .. 255 (down)
    std::uint8_t pad;            // four-wheel drive: bit 7 fitted, bits 0-1 mode, bit 2 rear diff locked, bit 3 change pending (older hosts send 0)
    // followed by TelemetryPacketV1 (160 bytes), nodes * 3 floats (positions), wheels * 3 floats (steer, spin, compression);
    // an articulated vehicle sends the tractor's nodes and wheels followed by the semi-trailer's
};
#pragma pack(pop)

// Encoding helpers shared by the host (Session) and the station client.
StationInputPacket encodeInputs(const DriverInputs& in, std::uint32_t seq, std::uint32_t generation);
DriverInputs decodeInputs(const StationInputPacket& p);
std::string encodeWorldSnapshot(const Session& s, int receiverSlot, std::uint32_t seq);
std::string encodeVehicleState(const Session& s, int slot, std::uint32_t seq);

// Driver-station side of the protocol, used by ids_viewer --join and by the tests.
class StationClient {
public:
    bool connect(const std::string& host, int port);   // port = base + slot
    void sendInputs(const DriverInputs& in);
    Json request(const std::string& cmd, double timeoutS = 1.0);   // blocking text command (join, info, log ...)
    // Receive pending packets and apply them to `mirror` (a Session loaded with the same shared
    // lesson, never ticked locally). Returns true when anything was applied.
    bool poll(Session& mirror);
    bool connected() const;                 // snapshots seen in the last second
    std::uint32_t hostGeneration() const { return generation_; }
    bool generationChanged() const { return generationChanged_; }
    void clearGenerationChanged() { generationChanged_ = false; }
    int slot() const { return slot_; }
    double hostTime() const { return hostTime_; }
    std::uint32_t hostStatus() const { return status_; }
    // Latest status of a slot (score, flags) from its vehicle packet.
    struct SlotStatus { float score = 100, passMark = 70; std::uint32_t flags = 0; };
    const std::vector<SlotStatus>& slotStatus() const { return slotStatus_; }
    // The host's event log, kept up to date by requestLog() (send) and poll() (receive).
    void requestLog();
    const std::vector<std::string>& log() const { return log_; }
    float payloadKg(int slot) const { return slot >= 0 && slot < static_cast<int>(payload_.size()) ? payload_[static_cast<std::size_t>(slot)] : 0.f; }

private:
    UdpSocket sock_;
    std::string host_; int port_ = 0;
    int slot_ = 0;
    std::uint32_t seq_ = 0, generation_ = 0;
    bool generationChanged_ = false;
    double lastPacket_ = -1e9;
    double hostTime_ = 0;
    std::uint32_t status_ = 0;
    std::vector<SlotStatus> slotStatus_;
    std::vector<std::string> log_;
    std::vector<float> payload_;
    std::size_t logNext_ = 0;
    double logGeneration_ = -1;
};

}  // namespace ids
