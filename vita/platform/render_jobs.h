// Snapshots belong to the submitting game code. A slot may be written again
// only when reusable() succeeds. A completed snapshot stays readable until
// that producer submits the slot again.
#pragma once
namespace revcs { namespace render {
enum Job { WaterJob, CityJob, JobCount };
bool reusable(Job job);
void prepare(Job job, void (*run)());
bool ready(Job job);
void late(Job job);
} }
