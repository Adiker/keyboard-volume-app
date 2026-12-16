#include "pwutils.h"

#include <QCoreApplication>
#include <QTextStream>

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() == 2 && args[1] == QStringLiteral("snapshot"))
    {
        const PipeWireSnapshot snapshot = inspectPipeWire();
        QTextStream out(stdout);
        for (const PipeWireNode& node : snapshot.nodes)
        {
            out << "id=" << node.id << " class=" << node.mediaClass << " name=" << node.name
                << " binary=" << node.binary << " raw=" << node.rawVolume
                << " visible=" << node.visibleVolume()
                << " hidden=" << (node.hasHiddenVolumeMultiplier() ? "true" : "false") << '\n';
        }
        return 0;
    }
    if (args.size() != 3 ||
        (args[1] != QStringLiteral("inspect") && args[1] != QStringLiteral("reuse") &&
         args[1] != QStringLiteral("identity") && args[1] != QStringLiteral("restore")))
    {
        QTextStream(stderr)
            << "usage: pw_volume_test_helper inspect|reuse|identity|restore NODE_ID | snapshot\n";
        return 2;
    }

    bool ok = false;
    const uint32_t nodeId = args[2].toUInt(&ok);
    if (!ok) return 2;
    PipeWireVolumeBackend backend;
    const auto node = backend.readNode(nodeId);
    if (!node) return 1;

    if (args[1] == QStringLiteral("reuse"))
    {
        const uint64_t firstGeneration = backend.connectionGeneration();
        const auto secondRead = backend.readNode(nodeId);
        const uint64_t secondGeneration = backend.connectionGeneration();
        if (!secondRead || firstGeneration == 0 || secondGeneration != firstGeneration) return 1;
        QTextStream(stdout) << "connection_generation=" << firstGeneration << " reused=true\n";
        return 0;
    }

    if (args[1] == QStringLiteral("restore"))
    {
        // A stale registry entry for an unrelated stream must not invalidate
        // the connection generation protecting the ducking snapshot.
        const auto write = [&](const QList<double>& channels)
        {
            return backend.setVisibleChannelVolumes(nodeId, channels, node->objectSerial,
                                                    node->connectionGeneration);
        };
        if (!write({0.2, 0.2})) return 1;
        constexpr uint32_t missing = 0x7ffffffeU;
        if (backend.readNode(missing) || backend.setVisibleChannelVolumes(missing, {0.5, 0.5}))
            return 1;
        if (!write({0.6, 0.8})) return 1;
        const auto restored = backend.readNode(nodeId);
        if (!restored || restored->connectionGeneration != node->connectionGeneration ||
            restored->objectSerial != node->objectSerial || restored->channelVolumes.size() != 2 ||
            qAbs(restored->channelVolumes[0] - 0.216) > 0.001 ||
            qAbs(restored->channelVolumes[1] - 0.512) > 0.001)
            return 1;
        return write({1.0, 1.0}) ? 0 : 1;
    }

    if (args[1] == QStringLiteral("identity"))
    {
        if (node->objectSerial.isEmpty() || node->connectionGeneration == 0) return 1;
        const QList<double> channels{0.12, 0.12};
        if (backend.setVisibleChannelVolumes(nodeId, channels, node->objectSerial + "-wrong",
                                             node->connectionGeneration))
            return 1;
        if (backend.setVisibleChannelVolumes(nodeId, channels, node->objectSerial,
                                             node->connectionGeneration + 1))
            return 1;
        const auto unchanged = backend.readNode(nodeId);
        if (!unchanged || unchanged->channelVolumes != node->channelVolumes ||
            unchanged->rawVolume != node->rawVolume)
            return 1;
        return 0;
    }

    QTextStream out(stdout);
    out << "id=" << node->id << " raw=" << node->rawVolume << " visible=" << node->visibleVolume()
        << " effective=" << node->effectiveVolume()
        << " hidden=" << (node->hasHiddenVolumeMultiplier() ? "true" : "false") << " channels=";
    for (qsizetype i = 0; i < node->channelVolumes.size(); ++i)
    {
        if (i > 0) out << ',';
        out << node->channelVolumes[i];
    }
    out << '\n';
    return 0;
}
