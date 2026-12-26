/*
 * bluetooth_check.cpp -- pairing and the serial port, against a BlueZ of this
 * program's own on a bus of its own. From defeatist-music-player's.
 *
 *     bluetooth_check <dbus-daemon>
 *     bluetooth_check --serve     on $DBUS_SYSTEM_BUS_ADDRESS, for pictures
 *
 * SPDX-License-Identifier: MIT
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <list>
#include <mutex>
#include <string>
#include <sys/wait.h>
#include <systemd/sd-bus.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "bluetooth.h"
#include "fake_elm.h"

using platform::Bluetooth;
using platform::BtDevice;
using platform::BtNote;
using platform::BtPrompt;
using Clock = std::chrono::steady_clock;

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { s_fail++; std::printf("FAIL %s:%d: ", __func__, __LINE__); \
    std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const char* const kSerial = "00001101-0000-1000-8000-00805f9b34fb";
static const char* const kPhone = "0000111f-0000-1000-8000-00805f9b34fb";

/* ------------------------------------------------------------------ */
/* The other side                                                      */
/* ------------------------------------------------------------------ */

struct Dev {
    std::string path, address, name;
    enum How { Elm, Phone, Silent, Unnamed } how;
    int paired = 0, trusted = 0, connected = 0, shown = 0;
    int16_t rssi = -60;
    sd_bus_slot* slot = nullptr;
};

struct Adapter {
    int powered = 1, discovering = 0;
};

struct Mock {
    sd_bus* bus = nullptr;
    Adapter on;
    std::list<Dev> devs;
    std::string agent_bus, agent, profile;
    std::vector<std::pair<Clock::time_point, std::function<void()>>> later;
    std::atomic<bool> quit{false};

    static Mock& me() { static Mock m; return m; }
    std::mutex m;                       /* later's: the checks put things in it */
    void in(int ms, std::function<void()> f) {
        std::lock_guard<std::mutex> l(m);
        later.emplace_back(Clock::now() + std::chrono::milliseconds(ms), std::move(f));
    }
    Dev* find(const char* path) { for (auto& d : devs) if (d.path == path) return &d; return nullptr; }

    static int uuids(sd_bus*, const char* path, const char*, const char*, sd_bus_message* m, void*, sd_bus_error*) {
        const Dev* d = me().find(path);
        return d && d->how == Dev::Elm ? sd_bus_message_append(m, "as", 1, kSerial) : sd_bus_message_append(m, "as", 1, kPhone);
    }
    static int name(sd_bus*, const char* path, const char*, const char*, sd_bus_message* m, void*, sd_bus_error*) {
        const Dev* d = me().find(path);
        return sd_bus_message_append(m, "s", d ? d->name.c_str() : "cardputer");
    }
    static int changed(sd_bus* b, const char* path, const char* what, const char* property, sd_bus_message* m, void* u, sd_bus_error*) {
        const int r = sd_bus_message_read(m, "b", u);
        if (r >= 0) sd_bus_emit_properties_changed(b, path, what, property, nullptr);
        return r;
    }
    static int address(sd_bus*, const char*, const char*, const char*, sd_bus_message* m, void* u, sd_bus_error*) {
        return sd_bus_message_append(m, "s", static_cast<Dev*>(u)->address.c_str());
    }

    void tell(Dev& d, const char* property) { sd_bus_emit_properties_changed(bus, d.path.c_str(), "org.bluez.Device1", property, nullptr); }

    void show(Dev& d) {
#define DEVICE \
            SD_BUS_PROPERTY("Address", "s", &Mock::address, 0, 0), \
            SD_BUS_PROPERTY("UUIDs", "as", &Mock::uuids, 0, 0), \
            SD_BUS_PROPERTY("RSSI", "n", nullptr, offsetof(Dev, rssi), 0), \
            SD_BUS_PROPERTY("Paired", "b", nullptr, offsetof(Dev, paired), SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE), \
            SD_BUS_WRITABLE_PROPERTY("Trusted", "b", nullptr, &Mock::changed, offsetof(Dev, trusted), SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE | SD_BUS_VTABLE_UNPRIVILEGED), \
            SD_BUS_PROPERTY("Connected", "b", nullptr, offsetof(Dev, connected), SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE), \
            SD_BUS_METHOD("Pair", "", "", &Mock::on_device, SD_BUS_VTABLE_UNPRIVILEGED), \
            SD_BUS_METHOD("Disconnect", "", "", &Mock::on_device, SD_BUS_VTABLE_UNPRIVILEGED), \
            SD_BUS_METHOD("ConnectProfile", "s", "", &Mock::on_device, SD_BUS_VTABLE_UNPRIVILEGED), \
            SD_BUS_VTABLE_END
        static const sd_bus_vtable named[] = {
            SD_BUS_VTABLE_START(0),
            SD_BUS_PROPERTY("Name", "s", &Mock::name, 0, 0),
            SD_BUS_PROPERTY("Alias", "s", &Mock::name, 0, 0),
            DEVICE,
        };
        static const sd_bus_vtable unnamed[] = {SD_BUS_VTABLE_START(0), DEVICE};
        if (d.slot) return;
        sd_bus_add_object_vtable(bus, &d.slot, d.path.c_str(), "org.bluez.Device1", d.how == Dev::Unnamed ? unnamed : named, &d);
        sd_bus_emit_object_added(bus, d.path.c_str());
    }

    /* To the agent; `then` gets whether it said yes, and what. */
    struct Asked { Mock* m; std::function<void(bool, sd_bus_message*)> then; };
    template <class... A> void ask(const char* method, std::function<void(bool, sd_bus_message*)> then, const char* types, A... a) {
        if (agent.empty()) return then(false, nullptr);
        auto* k = new Asked{this, std::move(then)};
        sd_bus_call_method_async(bus, nullptr, agent_bus.c_str(), agent.c_str(), "org.bluez.Agent1", method,
                                 [](sd_bus_message* m, void* u, sd_bus_error*) {
                                     auto* x = static_cast<Asked*>(u);
                                     x->then(!sd_bus_message_is_method_error(m, nullptr), m);
                                     delete x;
                                     return 0;
                                 }, k, types, a...);
    }

    static int on_device(sd_bus_message* m, void* u, sd_bus_error* e) {
        Mock& k = me();
        Dev& d = *static_cast<Dev*>(u);
        const std::string method = sd_bus_message_get_member(m);
        const auto connected = [&](int on) { d.connected = on; k.tell(d, "Connected"); };
        if (method == "Disconnect") {
            connected(0);
            return sd_bus_reply_method_return(m, "");
        }
        if (method == "ConnectProfile") {
            const char* what = "";
            sd_bus_message_read(m, "s", &what);
            if (d.how != Dev::Elm || std::strcmp(what, kSerial)) return sd_bus_error_set(e, "org.bluez.Error.NotAvailable", "br-connection-profile-unavailable");
            if (k.profile.empty()) return sd_bus_error_set(e, "org.bluez.Error.Failed", "nobody has registered for it");
            const int fd = fake_elm();
            connected(1);
            sd_bus_message *call = nullptr;
            sd_bus_message_new_method_call(k.bus, &call, k.agent_bus.c_str(), k.profile.c_str(), "org.bluez.Profile1", "NewConnection");
            sd_bus_message_append(call, "oha{sv}", d.path.c_str(), fd, 0);
            sd_bus_call_async(k.bus, nullptr, call, [](sd_bus_message*, void*, sd_bus_error*) { return 0; }, nullptr, 0);
            sd_bus_message_unref(call);
            close(fd);          /* the message has its own */
            return sd_bus_reply_method_return(m, "");
        }
        if (d.how == Dev::Silent) return sd_bus_error_set(e, "org.bluez.Error.ConnectionAttemptFailed", "Page Timeout");
        sd_bus_message_ref(m);
        const auto done = [&k, &d, m](bool ok, sd_bus_message*) {
            if (!ok) {
                sd_bus_reply_method_errorf(m, "org.bluez.Error.AuthenticationFailed", "Authentication Failed");
            } else {
                d.paired = 1;
                k.tell(d, "Paired");
                sd_bus_reply_method_return(m, "");
            }
            sd_bus_message_unref(m);
        };
        if (d.how == Dev::Phone) {
            k.ask("RequestConfirmation", done, "ou", d.path.c_str(), uint32_t{42917});
        } else if (d.how == Dev::Elm) {
            k.ask("RequestPinCode", [done](bool ok, sd_bus_message* r) {
                const char* pin = "";
                if (ok) sd_bus_message_read(r, "s", &pin);
                done(ok && !std::strcmp(pin, "1234"), nullptr);
            }, "o", d.path.c_str());
        } else {
            k.in(200, [done] { done(true, nullptr); });
        }
        return 1;
    }

    static int on_adapter(sd_bus_message* m, void*, sd_bus_error*) {
        Mock& k = me();
        const std::string method = sd_bus_message_get_member(m);
        const auto tell = [&] { sd_bus_emit_properties_changed(k.bus, "/org/bluez/hci0", "org.bluez.Adapter1", "Discovering", nullptr); };
        if (method == "StartDiscovery") {
            k.on.discovering = 1;
            tell();
            int ms = 200;
            for (auto& d : k.devs) k.in(ms += 150, [&k, &d] { k.show(d); });
        } else if (method == "StopDiscovery") {
            k.on.discovering = 0;
            tell();
        } else if (method == "RemoveDevice") {
            const char* path = "";
            sd_bus_message_read(m, "o", &path);
            if (Dev* d = k.find(path)) {
                d->paired = d->trusted = 0;
                sd_bus_emit_object_removed(k.bus, path);
                d->slot = sd_bus_slot_unref(d->slot);
            }
        }
        return sd_bus_reply_method_return(m, "");
    }

    static int on_manager(sd_bus_message* m, void*, sd_bus_error*) {
        Mock& k = me();
        if (!std::strcmp(sd_bus_message_get_member(m), "RegisterAgent")) {
            const char *path = "", *can = "";
            sd_bus_message_read(m, "os", &path, &can);
            k.agent = path;
            k.agent_bus = sd_bus_message_get_sender(m);
        } else if (!std::strcmp(sd_bus_message_get_member(m), "RegisterProfile")) {
            const char *path = "", *uuid = "";
            sd_bus_message_read(m, "os", &path, &uuid);
            if (!std::strcmp(uuid, kSerial)) k.profile = path;
        }
        return sd_bus_reply_method_return(m, "");
    }

    bool start(const std::string& address) {
        static const sd_bus_vtable adapter[] = {
            SD_BUS_VTABLE_START(0),
            SD_BUS_PROPERTY("Alias", "s", &Mock::name, 0, 0),
            SD_BUS_WRITABLE_PROPERTY("Powered", "b", nullptr, &Mock::changed, offsetof(Adapter, powered), SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE | SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_PROPERTY("Discovering", "b", nullptr, offsetof(Adapter, discovering), SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_METHOD("StartDiscovery", "", "", &Mock::on_adapter, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("StopDiscovery", "", "", &Mock::on_adapter, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("SetDiscoveryFilter", "a{sv}", "", &Mock::on_adapter, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("RemoveDevice", "o", "", &Mock::on_adapter, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_VTABLE_END,
        };
        static const sd_bus_vtable manager[] = {
            SD_BUS_VTABLE_START(0),
            SD_BUS_METHOD("RegisterAgent", "os", "", &Mock::on_manager, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("RequestDefaultAgent", "o", "", &Mock::on_manager, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_VTABLE_END,
        };
        static const sd_bus_vtable profiles[] = {
            SD_BUS_VTABLE_START(0),
            SD_BUS_METHOD("RegisterProfile", "osa{sv}", "", &Mock::on_manager, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_VTABLE_END,
        };
        const auto add = [&](const char* id, const char* n, Dev::How h) { Dev d{}; d.path = std::string("/org/bluez/hci0/dev_") + id; d.address = id; std::replace(d.address.begin(), d.address.end(), '_', ':'); d.name = n; d.how = h; devs.push_back(d); };
        add("00_00_00_00_00_01", "A Phone", Dev::Phone);
        add("00_00_00_00_00_02", "", Dev::Unnamed);
        add("00_00_00_00_00_03", "OBDII", Dev::Elm);
        add("00_00_00_00_00_04", "Vgate in the Garage", Dev::Silent);
        return sd_bus_new(&bus) >= 0 && sd_bus_set_address(bus, address.c_str()) >= 0 && sd_bus_set_bus_client(bus, 1) >= 0 &&
               sd_bus_start(bus) >= 0 && sd_bus_add_object_manager(bus, nullptr, "/") >= 0 &&
               sd_bus_add_object_vtable(bus, nullptr, "/org/bluez", "org.bluez.AgentManager1", manager, this) >= 0 &&
               sd_bus_add_object_vtable(bus, nullptr, "/org/bluez", "org.bluez.ProfileManager1", profiles, this) >= 0 &&
               sd_bus_add_object_vtable(bus, nullptr, "/org/bluez/hci0", "org.bluez.Adapter1", adapter, &on) >= 0 &&
               sd_bus_request_name(bus, "org.bluez", 0) >= 0;
    }

    void run() {
        while (!quit) {
            while (sd_bus_process(bus, nullptr) > 0) {}
            std::vector<std::function<void()>> due;
            {
                std::lock_guard<std::mutex> l(m);
                for (size_t i = 0; i < later.size();) {
                    if (later[i].first > Clock::now()) { i++; continue; }
                    due.push_back(std::move(later[i].second));
                    later.erase(later.begin() + static_cast<std::ptrdiff_t>(i));
                }
            }
            for (const auto& f : due) f();
            sd_bus_wait(bus, 20000);
        }
        for (auto& d : devs) sd_bus_slot_unref(d.slot);
        sd_bus_flush_close_unref(bus);
    }
};

/* ------------------------------------------------------------------ */

template <class F> static bool until(F f, int ms = 8000) {
    for (int i = 0; i < ms / 10; i++) {
        if (f()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

static BtDevice device(const Bluetooth& b, const char* name) {
    for (const auto& d : b.state().devices) if (d.name == name) return d;
    return {};
}

static BtNote note(Bluetooth& b) {
    BtNote n = BtNote::None;
    std::string why;
    until([&] { return (n = b.take_note(why)) != BtNote::None; }, 12000);
    return n;
}

static bool prompted(const Bluetooth& b, BtPrompt::Kind k) { return until([&] { return b.state().prompt.kind == k; }); }

static void checks(const std::string& address) {
    Mock& mock = Mock::me();
    std::atomic<int> got{-1};
    Bluetooth b([&](int fd) { got = fd; });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(!b.state().here, "there is a BlueZ before there is");
    CHECK(mock.start(address), "no pretend BlueZ");
    std::thread t([&] { mock.run(); });
    CHECK(until([&] { return b.state().here && b.state().powered; }), "it does not see BlueZ come");
    b.search(true);
    CHECK(until([&] { return b.state().devices.size() == 4 && b.state().searching; }), "%zu found", b.state().devices.size());
    const auto first = b.state().devices;
    CHECK(first.size() == 4 && first[0].name == "OBDII" && first[0].likely && first[0].serial && first[0].rssi == -60 && first[1].likely && !first[2].likely, "the likely ones are not first");
    CHECK(device(b, "00:00:00:00:00:02").path.size(), "one without a name is not shown by its address");

    const std::string obd = device(b, "OBDII").path;
    b.pair(obd);
    CHECK(prompted(b, BtPrompt::Type) && b.state().prompt.name == "OBDII", "no PIN asked for");
    b.answer(b.state().prompt.id, true, "9999");
    CHECK(note(b) == BtNote::Refused && !device(b, "OBDII").paired && got == -1, "a wrong PIN");
    b.pair(obd);
    CHECK(prompted(b, BtPrompt::Type), "not asked again");
    b.answer(b.state().prompt.id, true, "1234");
    CHECK(note(b) == BtNote::Connected && got >= 0, "no serial port");
    CHECK(until([&] { const auto d = device(b, "OBDII"); return d.paired && d.connected && b.state().busy.empty(); }), "something is left");
    CHECK(::send(got, "ATI\r", 4, 0) == 4, "it cannot be written");
    std::string said;
    for (char c; said.find('>') == std::string::npos && recv(got, &c, 1, 0) == 1;) said += c;
    CHECK(said.find("ELM327") != std::string::npos, "it says %s", said.c_str());
    close(got.exchange(-1));

    b.disconnect(obd);
    CHECK(until([&] { return !device(b, "OBDII").connected; }), "it stays");
    b.connect(obd);
    CHECK(note(b) == BtNote::Connected && got >= 0, "not again");
    close(got.exchange(-1));

    b.pair(device(b, "A Phone").path);
    CHECK(prompted(b, BtPrompt::Confirm) && b.state().prompt.number == "042917", "its number: %s", b.state().prompt.number.c_str());
    b.answer(b.state().prompt.id, true);
    CHECK(note(b) == BtNote::NoSerial, "a phone is no adapter");
    b.pair(device(b, "Vgate in the Garage").path);
    CHECK(note(b) == BtNote::NoAnswer, "the one that does not answer");

    b.forget(obd);
    CHECK(until([&] { return device(b, "OBDII").path.empty(); }), "it is not forgotten");
    b.power(false);
    CHECK(until([&] { return !b.state().powered; }), "not off");
    mock.quit = true;
    t.join();
    CHECK(until([&] { return !b.state().here; }), "BlueZ is gone and it has not seen");
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    if (argc >= 2 && !std::strcmp(argv[1], "--serve")) {
        const char* a = std::getenv("DBUS_SYSTEM_BUS_ADDRESS");
        if (!a || !Mock::me().start(a)) return 1;
        Mock::me().run();
        return 0;
    }
    if (argc != 2) return 2;
    namespace fs = std::filesystem;
    /* Not in the build folder: a socket's path has room for 107 characters,
     * and GitHub's runner has more than that before its name. */
    char made[] = "/tmp/bluetooth_check.XXXXXX";
    if (!mkdtemp(made)) return 1;
    const fs::path dir = made;
    const std::string address = "unix:path=" + (dir / "bus").string();
    std::ofstream(dir / "bus.conf") << "<busconfig><type>system</type><listen>" << address << "</listen><auth>EXTERNAL</auth>"
        "<policy context=\"default\"><allow user=\"*\"/><allow own=\"*\"/><allow send_type=\"method_call\"/><allow send_type=\"signal\"/>"
        "<allow send_requested_reply=\"true\"/><allow receive_type=\"method_call\"/><allow receive_type=\"signal\"/><allow receive_requested_reply=\"true\"/></policy></busconfig>";
    const pid_t daemon = fork();
    if (!daemon) {
        execl(argv[1], argv[1], "--nofork", ("--config-file=" + (dir / "bus.conf").string()).c_str(), nullptr);
        _exit(127);
    }
    if (until([&] { return fs::exists(dir / "bus"); })) {
        setenv("DBUS_SYSTEM_BUS_ADDRESS", address.c_str(), 1);
        checks(address);
    } else {
        CHECK(false, "no bus: what %s says is above", argv[1]);
    }
    kill(daemon, SIGTERM);
    waitpid(daemon, nullptr, 0);
    fs::remove_all(dir);
    if (s_fail) std::printf("%d FAILED\n", s_fail);
    else std::printf("all passed\n");
    return s_fail != 0;
}
