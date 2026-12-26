package org.pal4.port

import `in`.dragonbra.javasteam.enums.EResult
import `in`.dragonbra.javasteam.networking.steam3.ProtocolTypes
import `in`.dragonbra.javasteam.steam.steamclient.configuration.SteamConfiguration
import `in`.dragonbra.javasteam.protobufs.steamclient.SteammessagesAuthSteamclient.EAuthSessionGuardType.*
import `in`.dragonbra.javasteam.steam.authentication.AuthPollResult
import `in`.dragonbra.javasteam.steam.authentication.AuthSession
import `in`.dragonbra.javasteam.steam.authentication.CredentialsAuthSession
import `in`.dragonbra.javasteam.steam.authentication.AuthSessionDetails
import `in`.dragonbra.javasteam.steam.authentication.AuthenticationException
import `in`.dragonbra.javasteam.steam.authentication.IAuthenticator
import `in`.dragonbra.javasteam.steam.authentication.IChallengeUrlChanged
import `in`.dragonbra.javasteam.steam.handlers.steamuser.LogOnDetails
import `in`.dragonbra.javasteam.steam.handlers.steamuser.SteamUser
import `in`.dragonbra.javasteam.steam.handlers.steamuser.callback.LoggedOnCallback
import `in`.dragonbra.javasteam.steam.steamclient.SteamClient
import `in`.dragonbra.javasteam.steam.steamclient.callbacks.ConnectedCallback
import `in`.dragonbra.javasteam.steam.steamclient.callbacks.DisconnectedCallback
import kotlinx.coroutines.*
import kotlinx.coroutines.future.await
import org.bouncycastle.jce.provider.BouncyCastleProvider
import java.io.IOException
import java.security.SecureRandom
import java.security.Security

/** A foreground transfer. Only explicit opt-in permits a persistent Steam login. */
internal object SteamSession {
    private const val DEVICE = "OpenPAL4 Android"

    interface Prompts : IAuthenticator {
        fun qr(url: String)
        fun status(message: String)
        fun rememberFailed()
    }

    class Login(val details: AuthSessionDetails, val store: SteamLoginStore?, val saved: SteamLoginStore.Login?)

    // A temporary network, service or license error must not erase a usable login.
    internal fun needsNewLogin(result: EResult) = when (result) {
        EResult.InvalidPassword, EResult.Revoked, EResult.Expired, EResult.InvalidSignature,
        EResult.AccessDenied, EResult.AccountLogonDenied, EResult.AccountLoginDeniedNeedTwoFactor -> true
        else -> false
    }

    private suspend inline fun <reified T> SteamClient.waitFor(): T {
        while (true) {
            when (val event = waitForCallbackAsync()) {
                is T -> return event
                is DisconnectedCallback -> throw IOException("与 Steam 的连接中断，请重试。")
            }
        }
    }

    private suspend fun authenticate(session: AuthSession, prompts: Prompts, network: CoroutineScope): AuthPollResult {
        // Steam gives the poll interval in seconds. Do not use JavaSteam 1.8's
        // millisecond polling loop or retry non-code errors as if the code was wrong.
        if (session is CredentialsAuthSession) {
            when (val type = session.allowedConfirmations.firstOrNull()?.confirmationType) {
                k_EAuthSessionGuardType_None -> Unit
                k_EAuthSessionGuardType_DeviceConfirmation -> prompts.acceptDeviceConfirmation().await()
                k_EAuthSessionGuardType_EmailConfirmation -> prompts.status("请查看 Steam 验证邮件并确认登录。")
                k_EAuthSessionGuardType_EmailCode, k_EAuthSessionGuardType_DeviceCode -> {
                    var retry = false
                    while (true) {
                        val code = if (type == k_EAuthSessionGuardType_EmailCode)
                            prompts.getEmailCode(null, retry).await() else prompts.getDeviceCode(retry).await()
                        if (code.isBlank()) continue
                        try {
                            session.sendSteamGuardCode(code, type, network).await()
                            break
                        } catch (e: AuthenticationException) {
                            if (e.result != EResult.InvalidLoginAuthCode && e.result != EResult.TwoFactorCodeMismatch) throw e
                            retry = true
                        }
                    }
                }
                else -> throw IOException("此账号的验证方式暂不支持，请改用扫码登录。")
            }
        }
        while (true) {
            session.pollAuthSessionStatus(network).await()?.let { return it }
            delay((session.pollingInterval * 1000).toLong().coerceAtLeast(1000))
        }
    }

    private suspend fun freshLogin(client: SteamClient, network: CoroutineScope, login: Login,
                                   prompts: Prompts): SteamLoginStore.Login {
        val details = login.details
        details.deviceFriendlyName = DEVICE
        details.persistentSession = login.store != null
        details.authenticator = prompts
        prompts.status("正在等待 Steam 身份验证…")
        val session = if (details.username == null) {
            client.authentication.beginAuthSessionViaQR(details, network).await().also { qr ->
                qr.challengeUrlChanged = IChallengeUrlChanged { updated ->
                    updated?.let { prompts.qr(it.challengeUrl) }
                }
                prompts.qr(qr.challengeUrl)
            }
        } else {
            try { client.authentication.beginAuthSessionViaCredentials(details, network).await() }
            finally { details.password = null; details.username = null }
        }
        val result = authenticate(session, prompts, network)
        return SteamLoginStore.Login(result.accountName, result.refreshToken)
    }

    suspend fun use(login: Login, prompts: Prompts, transfer: suspend (SteamClient) -> Unit) {
        val details = login.details
        // The Android framework's stripped BC provider cannot satisfy JavaSteam's
        // named BC requests. Only the dedicated :steam process uses this provider.
        if (Security.getProvider("BC") !is BouncyCastleProvider) {
            val provider = BouncyCastleProvider()
            Security.removeProvider("BC")
            Security.addProvider(provider)
        }
        val network = CoroutineScope(Dispatchers.IO + SupervisorJob())
        val config = SteamConfiguration.create { it.withProtocolTypes(ProtocolTypes.WEB_SOCKET) }
        val client = SteamClient(config, network)
        val user = requireNotNull(client.getHandler<SteamUser>())
        try {
            prompts.status("正在连接 Steam…")
            withTimeout(45_000) {
                client.connect()
                client.waitFor<ConnectedCallback>()
            }
            withTimeout(240_000) {
                val credential = login.saved ?: freshLogin(client, network, login, prompts)
                prompts.status(if (login.saved != null) "正在恢复 Steam 登录…" else "已通过身份验证，正在登录 Steam…")
                user.logOn(LogOnDetails(username = credential.account, accessToken = credential.token,
                    shouldRememberPassword = login.store != null, machineName = DEVICE, loginID = SecureRandom().nextInt()))
                val result = client.waitFor<LoggedOnCallback>().result
                if (login.saved != null && needsNewLogin(result)) {
                    login.store?.clear()
                    throw IOException("Steam 要求重新验证，请输入账号密码或扫码登录。")
                }
                if (result != EResult.OK) throw IOException("Steam 登录未完成（$result）。")
                // Save before downloading, not at completion: interrupted downloads are the main use case.
                if (login.saved == null && login.store != null) {
                    try { login.store.save(credential) }
                    catch (_: IOException) { prompts.rememberFailed() }
                }
            }
            coroutineScope {
                // Drain callbacks throughout large transfers and stop on lost connection.
                val watcher = launch {
                    while (isActive) if (client.waitForCallbackAsync() is DisconnectedCallback)
                        throw IOException("Steam 连接已断开，请重新登录继续下载。")
                }
                try { transfer(client) } finally { watcher.cancel() }
            }
        } catch (e: AuthenticationException) {
            throw IOException("Steam 身份验证未通过（${e.result ?: "请检查账号与验证方式"}）。")
        } catch (_: TimeoutCancellationException) {
            throw IOException("Steam 请求超时，请检查网络后重试。")
        } finally {
            details.username = null
            details.password = null
            details.authenticator = null
            runCatching { if (client.isConnected) user.logOff() }
            runCatching { client.disconnect() }
            network.cancel()
        }
    }
}
