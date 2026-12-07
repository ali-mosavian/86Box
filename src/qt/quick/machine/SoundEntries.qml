// The machine's sound as entries (MenuEntries.js), for the macOS menu
// bar's Devices › Sound: mute, the volume in steps, the mixer, which is the
// strip's sound panel, and its MIDI music, as that panel has them: the
// output, a restart, resets to send and the synth's display.
import QtQuick
import Beigebox.Ui
import "MenuEntries.js" as MenuEntries

QtObject {
    id: root

    property Machine machine

    signal mixerRequested

    readonly property Sound sound: machine && machine.devices ? machine.devices.sound : null
    // The volume's steps, in dB, across the panel's range
    readonly property var steps: {
        const found = []
        for (let gain = sound ? sound.minGain : 0; sound && gain <= sound.maxGain; gain += 6)
            found.push(gain)
        return found
    }

    function percent(gain) {
        return qsTr("%1%").arg(sound.percentOf(gain))
    }

    function midiEntries() {
        if (sound.midiDevices.length === 0)
            return []
        const resets = [
            [qsTr("General MIDI on"), Sound.GeneralMidiOn],
            [qsTr("Roland GS reset"), Sound.RolandGsReset],
            [qsTr("Yamaha XG on"), Sound.YamahaXgOn],
            [qsTr("MT-32 reset"), Sound.Mt32Reset],
            [qsTr("All notes off"), Sound.AllNotesOff]
        ]
        return [
            { "kind": "section", "text": qsTr("MIDI music") },
            { "kind": "choice", "text": qsTr("Device"), "choices": sound.midiDevices, "current": sound.midiDevice,
              "run": args => sound.midiDevice = args.index },
            { "text": qsTr("Restart the device"), "enabled": sound.canRestartMidi, "run": () => sound.restartMidi() },
            { "kind": "submenu", "text": qsTr("Send a reset"), "enabled": sound.canSendMidi,
              "entries": resets.map(reset => ({ "text": reset[0], "run": () => sound.sendMidi(reset[1]) })) }
        ].concat(sound.display !== "" ? [
            { "kind": "check", "text": qsTr("Show the MIDI display"), "checked": sound.displayShown,
              "run": () => sound.displayShown = !sound.displayShown }
        ] : [])
    }

    readonly property var entries: !machine || !sound ? [] : [
        MenuEntries.keyed(machine, "mute", { "kind": "check", "text": qsTr("Mute"), "checked": machine.muted,
                                             "run": () => machine.muted = !machine.muted }),
        { "kind": "submenu", "text": qsTr("Volume"), "detail": percent(sound.volume), "enabled": !machine.muted,
          "entries": steps.map(gain => ({ "kind": "radio", "text": percent(gain), "checked": sound.volume === gain,
                                          "run": () => sound.volume = gain })) },
        { "text": qsTr("Mixer…"), "subtext": qsTr("Each source, louder or quieter, as the sound button shows it."),
          "run": () => root.mixerRequested() }
    ].concat(midiEntries())
}
