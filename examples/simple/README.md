<!-- Copyright (C) 2025-2026 RidgeRun, LLC (http://www.ridgerun.com)

SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-RidgeRun-Proprietary
-->

# Simple Web Page Example

This web page is probably the simplest example to get started with
`GstRrBrowserSink`.

## Running the Example

1. Run the pipeline in the `example/simple/`
   directory.

```bash
cd examples/simple
gst-launch-1.0 autovideosrc ! videoconvert ! queue ! \
    x264enc speed-preset=ultrafast tune=zerolatency key-int-max=30 ! \
    h264parse ! rrbrowsersink
```

Alternatively, you can run the pipeline from another location by setting
the `serve-path` GStreamer property:

```bash
rrbrowsersink serve-path=examples/simple/
```

Similarly, you can also choose a different port, bind address and
endpoint using GStreamer properties:

```bash
rrbrowsersink port=8888 address=127.0.0.1 endpoint=/camera1
```

2. Navigate to http://127.0.0.1:8080/ (or the selected port)

## Walkthrough

The page is rather simple. Here's the bare minimum you need:

1. You need a `video` element in your body. Give it a known id. None of the
   parameters other parameters are mandatory.

```html
<video autoplay playsinline controls class="browser-video" id="camera"></video>
```

2. In the `<scrip>` section of your page, create an instance of a
   `RrBrowserSink` and connect the stream to the `video` element
   using its id.

```javascript
import { RrBrowserSink } from "./rrbrowsersink.js";
//...
const rbs = new RrBrowserSink();
const url = "http://127.0.0.1:8080/endpoint"; // IP, PORT and ENDPOINT of the rrbrowsersink pipeline
const video_id = "camera"; // The ID assigned to the <video> element
rbs.connect(video_id, url);
```

> _Acknowledgement:_ The `rrbrowsersink.js` is based on `@medooze`
> (whip-whep-js project)[https://github.com/medooze/whip-whep-js].

### Advanced Usage

The `rrbrowsersink.js` helper is provided as a simple way to view the stream.
Advanced users can interact with the `rrbrowsersink` element directly using
`WebRTC` and the
[WHEP](https://www.ietf.org/archive/id/draft-murillo-whep-03.html) protocol.
Below is an example of a custom `WHEP` client.

1. Instance a `RTCPeerConnection` and assign the stream to the video element.

```javascript
const pc = new RTCPeerConnection({ bundlePolicy: "max-bundle" });
pc.addTransceiver("video");

pc.ontrack = (event) => {
  if (event.track.kind === "video") {
    document.getElementById("camera").srcObject = event.streams[0];
  }
};
```

3. Make standard [WHEP](https://www.ietf.org/archive/id/draft-murillo-whep-03.html)
   requests to the `rrbrowsersink` element. You don't need to do them manually, there are
   many utilities to perform them for you.

In this example we are using @medooze WHEP helper from
(whip-whep-js)[https://github.com/medooze/whip-whep-js], but any whep utility
should work.

```javascript
import { WHEPClient } from "./whep.js";
//...
const whep = new WHEPClient();
const url = "http://127.0.0.1:8080/"; // IP and PORT of the rrbrowsersink
whep.view(pc, url, null);
```
