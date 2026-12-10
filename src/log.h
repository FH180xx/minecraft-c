/*
 * log.h - tiny append-only UTF-8 log next to the executable, plus stderr.
 * In a -mwindows build there is no console, so mc.log is the only trace.
 */
#ifndef MC_LOG_H
#define MC_LOG_H

void mc_logf(const char *fmt, ...);

#endif
