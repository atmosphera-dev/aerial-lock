function shouldAdoptSleep({secure, checked, powers}) {
    return secure && !checked && powers.length > 0 && powers.every(power => power === "off")
}

function canCheckAdoption(secure, powers) {
    return secure && powers.length > 0 && powers.every(power => power === "on" || power === "off")
}

function shouldArmSleep({secure, arming, pending}) {
    return secure && !arming && !pending
}

function observationEnabled({arming, pending, asleep}) {
    return arming || pending || asleep
}

function shouldSendSleep({secure, arming, isIdle, fallback}) {
    return secure && arming && (isIdle || fallback)
}

function wakeForInput({asleep, pending}) {
    return asleep || pending
}

function wakeForResume({asleep, pending, wasIdle, isIdle}) {
    return wakeForInput({asleep, pending}) && wasIdle && !isIdle
}

function timerReady({secure, sleepEnabled, timerIdle, allowed, asleep, pending, arming}) {
    return secure && sleepEnabled && timerIdle && allowed
        && !asleep && !pending && !arming
}

function acceptTimerScan({secure, sleepEnabled, timerIdle, allowed, asleep, pending, arming, scanGeneration, idleGeneration, scanOnBattery, onBattery}) {
    return scanGeneration === idleGeneration
        && scanOnBattery === onBattery
        && timerReady({secure, sleepEnabled, timerIdle, allowed, asleep, pending, arming})
}
