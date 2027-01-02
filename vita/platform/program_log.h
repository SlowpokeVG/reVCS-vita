#pragma once

// What the program prints: log.txt and errors.txt of a run. A write to the memory card holds up its thread for 5 to 20 ms, and the line
// of the report every ten seconds was a missed picture each time. The text goes into memory, the writer of the trace takes it to the card.
namespace revcs::log {
// stdout and stderr go into these files. What goes to stderr is also added to the end of `all`, a file for all runs that is never emptied, under the name of the run
void open(const char *out, const char *errors, const char *all = nullptr, const char *run = nullptr); // errors nullptr: only into `all`
void later(); // from now on through memory: there is somebody who calls write()
void write(); // on the thread of the writer, every now and then
void now();   // what is left, and from now on every line at once: the program ends or has failed
}
