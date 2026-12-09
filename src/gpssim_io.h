/* gpssim_io.h - C interface between the GPS signal generator (gpssim.c)
 * and the host program. All gpssim_host_* functions are implemented by the
 * host (C++ side); gpssim_run() is implemented in gpssim.c.
 */
#ifndef GPSSIM_IO_H
#define GPSSIM_IO_H

#include <stddef.h>

#include "gpssim.h"

#ifdef __cplusplus
extern "C" {
#endif

/*! \brief Generator output sample rate [Hz] */
#define GPSSIM_SAMPLE_RATE (2500000)

/*! \brief Samples per generation step (0.1 s) */
#define NUM_IQ_SAMPLES (GPSSIM_SAMPLE_RATE / 10)

/*! \brief Opaque host handle */
typedef struct gpssim_host gpssim_host_t;

/*! \brief Generator options (field for field the uhdgps option_t,
 *  without the interactive mode) */
typedef struct {
	char navfile[MAX_CHAR];
	char almfile[MAX_CHAR];
	char umfile[MAX_CHAR];
	int staticLocationMode;
	int nmeaGGA;
	int iduration;
	int verb;
	gpstime_t g0;
	double llh[3];
	int timeoverwrite;
	int iono_enable;
	int tropo_enable;
	double elvmask;
	int path_loss_enable;
} gpssim_opt_t;

/*! \brief Called once, after the first 0.1 s block has been generated. */
void gpssim_host_ready(gpssim_host_t *h);

/*! \brief Block until n IQ samples fit in the FIFO.
 *  \returns Nonzero if stop was requested. */
int gpssim_host_wait_space(gpssim_host_t *h, size_t n);

/*! \brief Copy n interleaved int16 IQ samples into the FIFO. */
void gpssim_host_push(gpssim_host_t *h, const short *iq, size_t n);

/*! \brief Nonzero when the host wants the generator to stop. */
int gpssim_host_stop_requested(gpssim_host_t *h);

/*! \brief Generator entry point.
 *  \returns 0 on normal end (duration reached or stop requested),
 *           nonzero on error (bad input files, allocation failure). */
int gpssim_run(const gpssim_opt_t *opt, gpssim_host_t *h);

#ifdef __cplusplus
}
#endif

#endif
