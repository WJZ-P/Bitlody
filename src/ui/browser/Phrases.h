#pragma once
// Small songs that let a sound be heard: a line for a bass, a chord for a pad, a beat for drums, and for an effect
// something that shows what it does. They are in the key and tempo of the open song, so that a sound can be judged
// while the song plays. The open song itself is never touched.
#include "core/Model.h"
#include "core/Result.h"
#include "ui/browser/Catalogue.h"
#include "ui/browser/SampleIndex.h"

#include <juce_core/juce_core.h>

#include <string>

namespace bitlody::ui::browser {

struct Phrase {
    Project project;
    double tailSeconds = 1.0;           // what still sounds after the last note
    std::string note;                   // what is played: "C4", "Beat"; in the language of the interface
};

// `at`: where the tempo of the song is taken from.
Phrase phraseFor(const Catalogue::Sound& sound, const Project& song, Tick at, bool chinese);

// A clip of the song with the sound of its track. Plug-ins are left out, because loading them takes too long just to
// listen; then a built-in sound plays the notes.
Result<Phrase> phraseOfClip(const Project& song, ClipId clip, bool chinese);

// A MIDI file, with built-in sounds that come close to those it asks for.
Result<Phrase> phraseOfMidiFile(const juce::File& file, bool chinese);

// A loop in the tempo of the song.
Phrase loopInTempo(const juce::File& file, const SampleFacts& facts, const Project& song, Tick at);

}  // namespace bitlody::ui::browser
