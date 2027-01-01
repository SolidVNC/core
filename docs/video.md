# Video

When a part of the screen plays video, the server sends that part as H.264.
The other parts of the screen stay exact. When the video stops, the client
gets the exact pixels of that part also.

## How to use it

Set `ServerOptions::video` and `ClientOptions::video` to
`video::systemCodec()`. The value null is for no video. The first call of
`systemCodec()` can use some seconds, thus do not call it in the thread of the
windows. A session continues with the exact encodings if one side has no video
functions, or if they stop.

Give the user a setting that stops video. A decoder is a large program that
reads data from a different computer. A person who does not trust the server
can thus stop it.

## The functions of the system

SolidVNC has no H.264 functions of its own. It uses the functions that the
system or its hardware supplies:

| System | Library | Functions |
| --- | --- | --- |
| Linux, BSD | GStreamer 1.16 or later | The first elements of these lists that operate |
| Windows 7 and later | Media Foundation | The hardware encoders first, then the encoder and the decoder of Windows |
| macOS, iOS | VideoToolbox | The system selects the hardware if possible |
| Android 8 and later | MediaCodec | The decoder only. The system selects the hardware if possible. |
| All others | None | No video |

On Linux, the elements that encode are `vah264lpenc`, `vah264enc`, `nvh264enc`,
`qsvh264enc`, `openh264enc`. The elements that decode: `vah264dec`,
`nvh264dec`, `avdec_h264`, `openh264dec`. All except `avdec_h264` and the
`openh264` elements use the hardware.

The library loads GStreamer only when the program calls `systemCodec()`. A
computer without GStreamer operates without video. On Debian and Ubuntu, the
package `gstreamer1.0-plugins-bad` has the `openh264` elements.

`x264enc` is not in the list. Its license does not permit the commercial
version of SolidVNC.

The test `tests/data/gradient.h264` shows if a system uses the correct colors.
`openh264enc` made it. `tests/android/run.sh` does the test in the Android
emulator.

To add a system, derive classes from `VideoCodec`, `VideoEncoder` and
`VideoDecoder`, and return the codec in `systemCodec()`. Each picture must give
one frame immediately, thus do not use B-frames.

The encoder of Windows 7 can keep some frames before it gives a result. The server
examines this with a test frame, and then does not use the encoder.

## How the server finds a video

`VideoFinder` divides the screen into cells of 64 x 64 pixels:

1. A cell moves if it changes for 0.5 seconds, with no pause of more than
   0.25 seconds.
2. The largest group of cells that move can be a video. Its size must be
   160 x 120 pixels or more, and a minimum of one half of its cells must move.
3. A minimum of one third of these cells must have many colors, as a photo. Thus
   a page of text that scrolls stays exact.
4. The pixels that changed in the last second give the exact edges of the area.

The area becomes larger after 1.1 seconds, thus one change of text beside the
video does not start a new one. It becomes smaller only after 2 seconds,
because each new area starts a new video. The video ends when there is no change
for 0.3 seconds. The server then sends the exact pixels of 32 cells in each
update, so that other changes do not wait for a full photo.

`ServerScreen` does the search one time for all clients. Each session has its
own encoder.

## Data on the network

The session uses the public encoding "Open H.264" with the number 50:

| Field | Contents |
| --- | --- |
| Length | 32 bits, big-endian |
| Flags | 32 bits: 1 starts the video of this rectangle again, 2 ends all videos |
| Data | H.264 frames with start codes |

The server uses flag 2 when an area is new. The first frame of an area is a key
frame.

The server sends H.264 only to SolidVNC viewers. TigerVNC 1.13 also knows the
encoding, but it writes out of its memory if the video is narrower than the
picture, and then it stops. The client can read the H.264 data of other servers.

The client refuses a frame of more than 16 MB, and a video that is smaller than
its rectangle or much larger. It keeps a maximum of 8 videos. If its decoder
stops, it sends its list of encodings again without H.264 and asks for the full
picture.

## Bit rate

The largest bit rate is 3 bits each second for each pixel: 6.2 Mbit/s for
1920 x 1080 pixels. The smallest is 1/20 of this value. Between these limits,
the bit rate follows the speed of the network.

The server measures the time from an update to the next request of the client.
One part of this time is constant: the distance and the work of the client. The
other part grows with the size of the update. The class `VideoRate`
(`src/rfb/video_rate.h`) puts a line through the last pairs of size and time.
The slope of the line gives the speed of the network. Thus a client that is far
away or slow does not decrease the quality.

The server calculates the bit rate again after 10 frames, or after 0.7 seconds
on a slow network. One step decreases the rate to 50% or more, or increases it
by 25% or less.

We compared this method with a simpler one, which uses the smallest measured
time as the constant part. In a simulation with 2 Mbit/s, the simpler method gave
10 frames each second and this method gave 15. With real sessions, openh264 and
a stream of 1 Mbit/s, a window of 1280 x 720 pixels shows 19 frames each second.
With a constant bit rate, it is 9 (calculated from the size of the frames).

## Limits

- H.264 keeps one half of the color detail in each direction. Small colored text
  in a video is not sharp while the video plays.
- There is one video area for each screen.
- On Linux, we tested only the `openh264` elements and `avdec_h264`. We did not
  test hardware on Linux and Windows.
- Companies have patents on H.264. The system or the hardware supplies the
  functions, and SolidVNC contains none. Get the advice of a lawyer before you
  supply an encoder or a decoder with a product.
