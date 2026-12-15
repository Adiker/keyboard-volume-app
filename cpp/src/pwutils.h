#pragma once
#include "appaudiofilters.h"

#include <QString>
#include <QStringList>
#include <QList>
#include <QSet>
#include <cstdint>
#include <memory>
#include <optional>

struct PipeWireClient
{
    QString name;   // Display name: application.name or binary
    QString binary; // Stable control target: app binary or stream node name
    QString id;     // PipeWire global id for Client entries when known
};

struct PipeWireGlobalProps
{
    QString type{};
    QString name{};
    QString binary{};
    QString mediaClass{};
    QString nodeName{};
    QString objectId{};
    QString clientId{};
    QString mediaName{};
};

struct PipeWireNode
{
    uint32_t id = 0;
    QString name{};
    QString binary{};
    QString mediaClass{};
    QString nodeName{};
    QString objectSerial{};
    uint64_t connectionGeneration = 0;
    QString clientId{};
    QString mediaName{};
    // PipeWire client identity that owns the stream node.  Some applications
    // embed a renderer (for example mpv) and expose the node under the
    // renderer's name while the client remains the actual application.
    QString clientName{};
    QString clientBinary{};
    double rawVolume = 1.0;
    QList<double> channelVolumes{};
    bool muted = false;

    // KDE Plasma, pavucontrol and wpctl expose the per-channel values. PipeWire's
    // scalar SPA_PROP_volume is a separate multiplier and must stay at unity for
    // writes made by keyboard-volume-app.
    double visibleVolume() const;
    double effectiveVolume() const;
    bool hasHiddenVolumeMultiplier() const;
};

struct PipeWireSnapshot
{
    QList<PipeWireClient> clients;
    QList<PipeWireNode> nodes;
};

// Persistent libpipewire connection used by PaWorker. All methods must be
// called from the owning thread. A failed PipeWire core is discarded and
// reconnected lazily on the next operation.
class PipeWireVolumeBackend
{
  public:
    PipeWireVolumeBackend();
    ~PipeWireVolumeBackend();

    PipeWireVolumeBackend(const PipeWireVolumeBackend&) = delete;
    PipeWireVolumeBackend& operator=(const PipeWireVolumeBackend&) = delete;

    PipeWireSnapshot inspect(const QSet<QString>& systemBinaries = SYSTEM_BINARIES,
                             const QSet<QString>& skipAppNames = SKIP_APP_NAMES);
    QList<PipeWireClient> listClients(const QSet<QString>& systemBinaries = SYSTEM_BINARIES,
                                      const QSet<QString>& skipAppNames = SKIP_APP_NAMES);
    QList<PipeWireNode> findNodesForApp(const QString& appName,
                                        const QStringList& matchCandidates = {});
    std::optional<PipeWireNode> findNodeForApp(const QString& appName,
                                               const QStringList& matchCandidates = {});
    std::optional<PipeWireNode> readNode(uint32_t nodeId);

    bool setVisibleVolume(uint32_t nodeId, double volume, uint32_t channelCount = 2);
    bool setVisibleChannelVolumes(uint32_t nodeId, const QList<double>& channelVolumes,
                                  const QString& expectedSerial = {},
                                  uint64_t expectedGeneration = 0);
    bool restoreVolumeState(uint32_t nodeId, double rawVolume, const QList<double>& channelVolumes);
    bool setMute(uint32_t nodeId, bool muted);

    // Release the worker-owned connection during PaWorker cleanup. The next
    // operation reconnects lazily, so this is safe and idempotent.
    void close();

    // Diagnostic counter used by the isolated regression helper: repeated
    // healthy operations must keep the same connection generation.
    uint64_t connectionGeneration() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

// Pure helper used by tests and the live PipeWire snapshot path.
// Optional filter sets default to the built-in constants.
QList<PipeWireClient>
clientsFromPipeWireGlobals(const QList<PipeWireGlobalProps>& globals,
                           const QSet<QString>& systemBinaries = SYSTEM_BINARIES,
                           const QSet<QString>& skipAppNames = SKIP_APP_NAMES);

// Match a PipeWire node to an app. When the owning client is known, its
// identity is authoritative; otherwise fall back to the stream-node identity.
// This prevents an embedded renderer with a different application.name/node.name
// (for example limusic-app owning an mpv node) from being claimed by the
// renderer's separate profile.
bool pipeWireNodeMatchesApp(const PipeWireNode& node, const QStringList& candidates);

// Uses libpipewire to return idle PipeWire clients.
// Returns empty list on connection failure, timeout, or parse error.
QList<PipeWireClient> listPipeWireClients(const QSet<QString>& systemBinaries = SYSTEM_BINARIES,
                                          const QSet<QString>& skipAppNames = SKIP_APP_NAMES);

// Takes one registry snapshot and reads Props for every audio stream node.
PipeWireSnapshot inspectPipeWire(const QSet<QString>& systemBinaries = SYSTEM_BINARIES,
                                 const QSet<QString>& skipAppNames = SKIP_APP_NAMES);

// Uses libpipewire to inspect and update PipeWire stream node Props.
// Optional matchCandidates expand the lookup beyond appName (alias reverse
// resolution). Empty list → match appName only.
std::optional<PipeWireNode> findPipeWireNodeForApp(const QString& appName,
                                                   const QStringList& matchCandidates = {});
QList<PipeWireNode> findPipeWireNodesForApp(const QString& appName,
                                            const QStringList& matchCandidates = {});
std::optional<PipeWireNode> readPipeWireNode(uint32_t nodeId);

// An intentional volume change is always represented by channelVolumes while
// resetting the hidden scalar multiplier to 1.0. The state restore helper is
// reserved for sink moves: it writes back the exact pre-move representation and
// therefore never silently normalizes a discrepancy discovered during routing.
bool setPipeWireNodeVisibleVolume(uint32_t nodeId, double volume, uint32_t channelCount = 2);
bool setPipeWireNodeVisibleChannelVolumes(uint32_t nodeId, const QList<double>& channelVolumes);
// Compatibility wrapper for existing internal callers; now follows the same
// mixer-visible contract instead of writing SPA_PROP_volume directly.
bool setPipeWireNodeVolume(uint32_t nodeId, double volume);
bool restorePipeWireNodeVolumeState(uint32_t nodeId, double rawVolume,
                                    const QList<double>& channelVolumes);
bool setPipeWireNodeMute(uint32_t nodeId, bool muted);
