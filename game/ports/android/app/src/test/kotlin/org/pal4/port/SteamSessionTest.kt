package org.pal4.port

import `in`.dragonbra.javasteam.enums.EResult
import org.junit.Assert.*
import org.junit.Test

class SteamSessionTest {
    @Test fun rejectedLoginRequiresFreshAuthorization() {
        for (result in listOf(EResult.InvalidPassword, EResult.Revoked, EResult.Expired,
            EResult.AccountLoginDeniedNeedTwoFactor, EResult.AccountLogonDenied, EResult.InvalidSignature)) {
            assertTrue(SteamSession.needsNewLogin(result))
        }
    }

    @Test fun transientFailuresDoNotDiscardRememberedLogin() {
        for (result in listOf(EResult.OK, EResult.NoConnection, EResult.Timeout, EResult.ServiceUnavailable,
            EResult.AccountLoginDeniedThrottle)) {
            assertFalse(SteamSession.needsNewLogin(result))
        }
    }
}
