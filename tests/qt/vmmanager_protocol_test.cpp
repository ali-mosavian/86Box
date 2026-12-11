/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the VM manager protocol: each message a manager or a
 *          machine sends is read back as the same message on the other
 *          side.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <QJsonObject>
#include <QMetaEnum>

#include "qt_vmmanager_protocol.hpp"

namespace {

/* Sends each message of a kind and reads it back */
template <typename Message, typename Send, typename Read>
void
expectEveryMessageReadBack(Send send, Read read)
{
    const QMetaEnum messages = QMetaEnum::fromType<Message>();
    ASSERT_GT(messages.keyCount(), 1);
    for (int i = 0; i < messages.keyCount(); i++) {
        const auto message = static_cast<Message>(messages.value(i));
        EXPECT_EQ(read(send(message)), message) << messages.key(i);
    }
}

}

TEST(VMManagerProtocol, AManagersMessagesAreReadBackByTheMachine)
{
    VMManagerProtocol manager(VMManagerProtocol::Sender::Manager);
    expectEveryMessageReadBack<VMManagerProtocol::ManagerMessage>(
        [&manager](VMManagerProtocol::ManagerMessage message) { return manager.protocolManagerMessage(message); },
        &VMManagerProtocol::getManagerMessageType);
}

TEST(VMManagerProtocol, AMachinesMessagesAreReadBackByTheManager)
{
    VMManagerProtocol machine(VMManagerProtocol::Sender::Client);
    expectEveryMessageReadBack<VMManagerProtocol::ClientMessage>(
        [&machine](VMManagerProtocol::ClientMessage message) { return machine.protocolClientMessage(message); },
        &VMManagerProtocol::getClientMessageType);
}

TEST(VMManagerProtocol, AMessageNeitherSideKnowsIsUnknown)
{
    const QJsonObject message {
        { QStringLiteral("type"),    QStringLiteral("Client")      },
        { QStringLiteral("message"), QStringLiteral("NoSuchThing") }
    };
    EXPECT_EQ(VMManagerProtocol::getClientMessageType(message), VMManagerProtocol::ClientMessage::UnknownMessage);
    EXPECT_EQ(VMManagerProtocol::getManagerMessageType(message), VMManagerProtocol::ManagerMessage::UnknownMessage);
}

/* The Library's Insert an image… for a running machine */
TEST(VMManagerProtocol, InsertAnImageHasItsName)
{
    const QJsonObject message {
        { QStringLiteral("type"),    QStringLiteral("Manager")     },
        { QStringLiteral("message"), QStringLiteral("InsertImage") }
    };
    EXPECT_EQ(VMManagerProtocol::getManagerMessageType(message), VMManagerProtocol::ManagerMessage::InsertImage);
}

TEST(VMManagerProtocol, TheMessagesThatBringAWindowBackHaveTheirNames)
{
    EXPECT_EQ(VMManagerProtocol::managerMessageTypeToString(VMManagerProtocol::ManagerMessage::ShowWindow), QStringLiteral("ShowWindow"));
    EXPECT_EQ(VMManagerProtocol::clientMessageTypeToString(VMManagerProtocol::ClientMessage::ShowManager), QStringLiteral("ShowManager"));
}
