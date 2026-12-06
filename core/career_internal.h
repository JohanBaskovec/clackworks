/* What career.c shares with career_machine.c. */
#ifndef CLACK_CAREER_INTERNAL_H
#define CLACK_CAREER_INTERNAL_H

#include "career.h"

#define MINUTE_MS UINT64_C(60000)

void clack_career_emit(ClackCareer *c, ClackCareerEventKind kind, uint32_t staff, uint32_t page,
                       uint32_t index, int64_t amount);

/* Fill err and return false. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 3, 4)))
#endif
bool clack_career_refuse(ClackCareerError *err, const char *code, const char *fmt, ...);

/* True if c can pay `price`; else a not_enough_money refusal. */
bool clack_career_afford(const ClackCareer *c, int64_t price, ClackCareerError *err);

/* A fresh calculation of job type `job` (operands, answer, text; no id). */
void clack_career_draw_page(ClackCareer *c, uint32_t job, ClackPage *pg);

/* Idle operators start running commissioned machines nobody runs. */
void clack_career_assign_operators(ClackCareer *c);

#endif
