#ifndef CROSSLINK_APP_COVERAGETEST_COMMON_H
#define CROSSLINK_APP_COVERAGETEST_COMMON_H

/*
 * Includes
 */

#include "utassert.h"
#include "uttest.h"
#include "utstubs.h"

#include "cfe.h"
#include "crosslink_events.h"
#include "crosslink_app.h"
#include <string.h>

/*
 * Macro to call a function and check its int32 return code
 */
#define UT_TEST_FUNCTION_RC(func, exp)                                                                \
    {                                                                                                 \
        int32 rcexp = exp;                                                                            \
        int32 rcact = func;                                                                           \
        UtAssert_True(rcact == rcexp, "%s (%ld) == %s (%ld)", #func, (long)rcact, #exp, (long)rcexp); \
    }

/*
 * Macro to add a test case to the list of tests to execute
 */
#define ADD_TEST(test) UtTest_Add((Test_##test), Crosslink_UT_Setup, Crosslink_UT_TearDown, #test)

/*
 * Setup function prior to every test
 */
void Crosslink_UT_Setup(void);

/*
 * Teardown function after every test
 */
void Crosslink_UT_TearDown(void);

#endif /* CROSSLINK_APP_COVERAGETEST_COMMON_H */
