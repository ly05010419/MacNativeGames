# Height channels on macOS

Tears of the Kingdom 1.0.0 can send height channels to a Core Audio device configured for 5.1.2 or 7.1.4. Enable the experimental path for a new launch:

```sh
open --env TOTK_SPATIAL_OUTPUT=1 --env TOTK_DEBUG_LOG=1 "/path/to/Tears of the Kingdom.app"
```

The game supplies its usual 5.1 bed. For a mono voice with a matched source position, the host sends a copy of its decoded samples and listener-relative position to Apple's `AVAudioEnvironmentNode`. The host appends the resulting height channels to the device stream. The two extra rear channels in a 7.1.4 stream are silent in this implementation.

Log lines beginning with `Apple spatial:` report the selected height layout, failed render blocks, peak levels on each height channel, and the number of nonzero height frames handed to the device callback. A scene can have zero height output when its playing voices lack positional data or when the matched sources are below the listener.
