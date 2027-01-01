# Printing

A person prints on the remote computer, and the paper comes out of the printer
at the client. This function operates between two SolidVNC computers.

## The parts

| Part | Where | Work |
| --- | --- | --- |
| Virtual printer | Server program | Changes a document of the remote computer to a file |
| `rfb`, `files` | Core | Send the file with its settings to the client |
| `print` | Core | Writes and reads pictures of the pages |
| Output | Client program | Gives the file to the local printer |

The core has no printer driver and does not open a printer.

## Rules

- **The two sides must permit it.** This is `Feature::Printing`.
- **The client selects the printer.** It tells the server the name and the
  properties of one printer. It can change this printer at each time.
- **The client prints only formats that it told the server.** The core refuses
  a job with a different format. There is no format for printer commands,
  because they can change the settings of a printer.
- **A print job needs no question**, because the user permitted printing
  before. The client program can still ask before it prints.
- **A print job does not wait for files.** Each of the two types has its own 4
  places.

## The formats

| `PrintFormat` | Contents | When to use it |
| --- | --- | --- |
| `Pdf` | A PDF file | Almost always, if the client can print it |
| `Xps` | An XPS or OpenXPS file | Between two Windows computers |
| `PageImages` | Pictures of the pages | If the client can print no other format |

All clients with a printer must accept page images, also on Windows 95. Thus a
server always has a format to use.

A PDF file can come from a hostile server. Set `Printer::pdf` only if the
system or a safe library reads the file.

## The client

1. Permit `Feature::Printing` in `ClientOptions::features`.
2. Call `Session::setPrinter()` with the properties of the local printer. Call
   it again if the user selects a different one. A printer without a name tells
   the server that there is none.
3. Give `LocalFiles` a second directory for the print jobs. Only the owner can
   read these files.
4. `FileExchangeListener::onPrintJob()` tells that a job is on the disk. Print
   the file in a different thread, and then delete it. `FileTransfer::print` has
   the settings.

For page images, read the file with `print::PageImageReader`, and draw the rows
on the page of the printer.

The server gets "saved" when the file is on the disk of the client. It does not
know if the printer has paper.

## The server

1. Permit `Feature::Printing` with `ServerOptions::features` or `permit()`.
2. `onPrinterChanged()` gives the printer of the client. Use its paper size and
   its resolution for the virtual printer.
3. Select a format with `Printer::accepts()`. Write page images with
   `print::PageImageWriter`, or with `print::convertRaster()` if the system
   supplies a PWG raster file.
4. Call `FileExchange::send()` with the path, and the settings in
   `FileToSend::print`. The job waits if the client has no printer for it.
5. Delete the file when its transfer is `Done` or `Stopped`.

A service that has more than one client must select the client for the job.

## The format of page images

The file is one [zstd](https://www.rfc-editor.org/rfc/rfc8878) stream with a
window of up to 1 MB. Its contents are a PWG raster file (PWG 5102.4), which is
also the format of many printers without a driver. `print::convertRaster()` changes
such a file from a local program to page images. The colors are sRGB or gray,
with 8 bits. CUPS can print the file after `zstd -d`.

The reader does not trust the file. It keeps only one row in the memory, and
`fuzz_print` tests it with random data. We also compared the pages with the
reader and the writer of CUPS, and all pixels were the same.

## Size and speed

These are the values of `bench_print` for an A4 page with 300 dots in 25.4 mm
and colors. Such a page has 25 MB of pixels. The time is for one core of a 64-bit
processor.

| Page | File | Write | Read |
| --- | --- | --- | --- |
| White | Less than 1 KB | 1 ms | 0.2 ms |
| Text | 241 KB | 12 ms | 6 ms |
| A photo with noise | 21 MB | 174 ms | 39 ms |

For a page with text, other methods need more space:

| Method | Text with smooth edges |
| --- | --- |
| PWG raster without zstd | 2376 KB |
| JPEG, quality 90 | 1549 KB |
| PNG | 622 KB |
| zstd without PWG raster | 285 KB |
| zstd with PWG raster | 208 KB |

The first table uses a different page, thus its size is not the same. A JPEG file
is smaller for photos, but it changes the pixels. Use PDF for documents with
photos.

The zstd level is 3. With level 1, the photo needs 48 ms, but the text is 4 %
larger. With level 6, the text is 17 % smaller, but the photo needs 430 ms.
