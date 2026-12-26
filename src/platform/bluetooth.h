/*
 * bluetooth.h -- finding, pairing and connecting a Classic Bluetooth serial
 * adapter: BlueZ, over the system's D-Bus. From defeatist-music-player.
 *
 * This is BlueZ's agent while it runs, so a PIN is asked for on our own
 * screen, and its client for the serial port, so a connection arrives as a
 * file descriptor and needs neither rfcomm(1) nor root.
 *
 * One thread has the D-Bus connection; `opened` is called on it.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace platform {

struct BtDevice {
    std::string path, address, name;    /* name: the address, if it has said none */
    bool paired = false, connected = false;
    bool serial = false;        /* says that it has a serial port */
    bool likely = false;        /* is named as ELM327s are */
    int rssi = -999;
};

/* What the other side wants to be told. */
struct BtPrompt {
    enum Kind { None, Confirm, Allow, Type, Show } kind = None;
    std::string name, number;
    uint32_t id = 0;
};

enum class BtNote { None, Connected, NoAnswer, Refused, NoSerial, Failed };

struct BtState {
    bool here = false;          /* BlueZ, and an adapter */
    bool powered = false, searching = false;
    std::string alias;
    std::vector<BtDevice> devices;      /* paired first, then likely ones */
    std::string busy;           /* the path of one being paired or connected */
    BtPrompt prompt;
};

class Bluetooth {
public:
    /* `opened` gets a serial connection, and owns it. */
    explicit Bluetooth(std::function<void(int fd)> opened);
    ~Bluetooth();
    Bluetooth(const Bluetooth&) = delete;
    Bluetooth& operator=(const Bluetooth&) = delete;

    BtState state() const;
    /* What came of the last thing asked, once. `detail` is BlueZ's word. */
    BtNote take_note(std::string& detail);

    void power(bool on);
    void search(bool on);       /* for half a minute */
    void pair(const std::string& path);         /* and connect */
    void connect(const std::string& path);
    void disconnect(const std::string& path);
    void forget(const std::string& path);
    void answer(uint32_t id, bool yes, const std::string& text = "");

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace platform
