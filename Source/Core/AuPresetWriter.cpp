// Writes an .aupreset (the plist of kAudioUnitProperty_ClassInfo) for a hosted Audio Unit.
// Kept apart so the AudioToolbox / CoreServices names don't meet JUCE's.

#include <juce_core/juce_core.h>

#if JUCE_MAC
 #include <AudioToolbox/AudioToolbox.h>
#endif

namespace wt
{
    bool writeAuPreset (void* audioUnit, const juce::File& file, const juce::String& name)
    {
       #if JUCE_MAC
        if (audioUnit == nullptr)
            return false;

        CFPropertyListRef classInfo = nullptr;
        UInt32 size = sizeof (classInfo);
        if (AudioUnitGetProperty ((AudioUnit) audioUnit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &classInfo, &size) != noErr
            || classInfo == nullptr)
            return false;

        bool ok = false;
        if (CFGetTypeID (classInfo) == CFDictionaryGetTypeID())
        {
            CFMutableDictionaryRef dict = CFDictionaryCreateMutableCopy (kCFAllocatorDefault, 0, (CFDictionaryRef) classInfo);
            CFStringRef cfName = name.toCFString();
            CFDictionarySetValue (dict, CFSTR (kAUPresetNameKey), cfName);

            if (CFDataRef data = CFPropertyListCreateData (kCFAllocatorDefault, dict, kCFPropertyListXMLFormat_v1_0, 0, nullptr))
            {
                ok = file.replaceWithData (CFDataGetBytePtr (data), (size_t) CFDataGetLength (data));
                CFRelease (data);
            }
            CFRelease (cfName);
            CFRelease (dict);
        }
        CFRelease (classInfo);
        return ok;
       #else
        juce::ignoreUnused (audioUnit, file, name);
        return false;
       #endif
    }
}
