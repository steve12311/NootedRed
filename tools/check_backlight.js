// 用 osascript -l JavaScript 运行。仅取背光参数、亮度键计数和系统亮度日志中的数值。
ObjC.import('IOKit')
ObjC.import('CoreGraphics')
$.NSBundle.bundleWithPath('/System/Library/PrivateFrameworks/DisplayServices.framework').load
function optionalDisplayFunction(name, signature) {
    try {
        ObjC.bindFunction(name, signature)
        return $[name]
    } catch (_) { return null }
}
const needsSmoothing = optionalDisplayFunction('DisplayServicesNeedsBrightnessSmoothing', ['bool', ['unsigned int']])
const getBrightness = optionalDisplayFunction('DisplayServicesGetBrightness', ['int', ['unsigned int', 'float *']])
ObjC.bindFunction('IODisplayCreateInfoDictionary', ['id', ['unsigned int', 'unsigned int']])

function bezelTrace(lines, start, end, displayId) {
    const changes = [], osd = [], banners = []
    let lastMeter, lastRead, lastBanner
    for (const line of lines.split('\n')) {
        if (!line) continue
        let record
        try { record = JSON.parse(line) } catch (_) { continue }
        if (!record) continue
        // 在目标 x86_64 上 mach_absolute_time 的单位为纳秒，与 systemUptime 使用相同的时钟。
        const time = Math.round(record.machTimestamp / 1000000)
        if (!(time >= start && time <= end)) continue
        const message = record.eventMessage
        if (record.subsystem === 'com.apple.controlcenter' && record.category === 'system-banners') {
            const banner = /^showOSD: displayID: (\d+), imageID: continuousBrightness, priority: \d+, msecUntilFade: \d+, value: (\d+\.\d+), max: (\d+\.\d+)$/.exec(message)
            if (banner && Number(banner[1]) === displayId) {
                lastBanner = Number(banner[2]) + '/' + Number(banner[3])
                if (banners.length < 100) banners.push((time - start) + '=' + lastBanner)
            }
            continue
        }
        if (record.subsystem !== 'com.apple.BezelServices') continue
        const change = /^Display brightness changed from (\d+\.\d+) to (\d+\.\d+) \(delta=(-?\d+\.\d+)\)$/.exec(message)
        if (change) {
            lastRead = Number(change[2])
            if (changes.length < 100) changes.push((time - start) + '=' + Number(change[1]) + '>' + lastRead +
                                                    '(' + Number(change[3]) + ')')
        }
        const meter = /^Showing metered OSD: graphic:1 duration:-?\d+ priority:-?\d+ chiclets:(\d+) locked:0$/.exec(message)
        if (meter) {
            lastMeter = Number(meter[1])
            if (osd.length < 100) osd.push((time - start) + '=' + lastMeter)
        }
    }
    return 'ms=before>readback(delta), first 100\n' + (changes.join(' ') || 'unavailable') +
           '\nms=OSD request /10000, first 100\n' + (osd.join(' ') || 'unavailable') +
           '\nms=Control Center received value/max, first 100\n' + (banners.join(' ') || 'unavailable') +
           '\nLast logged readback ' + (lastRead === undefined ? 'unavailable' : lastRead) +
           ', last OSD request ' + (lastMeter === undefined ? 'unavailable' : lastMeter + '/10000') +
           ', last Control Center receipt ' + (lastBanner || 'unavailable')
}

function readBezel(start, end, displayId) {
    const task = $.NSTask.alloc.init
    task.launchPath = '/usr/bin/log'
    task.arguments = ['show', '--last', '20s', '--style', 'ndjson', '--predicate',
        '(subsystem == "com.apple.BezelServices" AND (eventMessage BEGINSWITH "Display brightness changed from " OR ' +
        'eventMessage BEGINSWITH "Showing metered OSD: graphic:1 ")) OR (subsystem == "com.apple.controlcenter" AND ' +
        'category == "system-banners" AND eventMessage CONTAINS "imageID: continuousBrightness,")']
    const pipe = $.NSPipe.pipe
    task.standardOutput = pipe
    task.standardError = $.NSFileHandle.fileHandleWithNullDevice
    task.launch
    const data = pipe.fileHandleForReading.readDataToEndOfFile
    task.waitUntilExit
    if (task.terminationStatus !== 0) return 'Brightness logs unavailable'
    return bezelTrace(ObjC.unwrap($.NSString.alloc.initWithDataEncoding(data, $.NSUTF8StringEncoding)), start, end, displayId)
}

function ambientCompensation(id) {
    try {
        ObjC.bindFunction('DisplayServicesAmbientLightCompensationEnabled', ['int', ['unsigned int', 'bool *']])
        const enabled = Ref()
        if ($.DisplayServicesAmbientLightCompensationEnabled(id, enabled) === 0) return Boolean(enabled[0])
    } catch (_) {}
    return 'unavailable'
}

function notificationTrace(lines, start, end) {
    const samples = []
    let betweenSteps = 0
    for (const line of lines.split('\n')) {
        const match = /^(\d+) (\d+\.\d+)$/.exec(line)
        if (!match) continue
        const time = Number(match[1]), value = Number(match[2])
        if (time >= start && time <= end && value <= 1) {
            samples.push((time - start) + '=' + value)
            if (Math.abs(value * 16 - Math.round(value * 16)) > 0.0001) betweenSteps++
        }
    }
    return 'DisplayServices notifications ' + samples.length + ', between 1/16 steps ' + betweenSteps +
           ', ms=value (last 200 in delivery order)\n' +
           (samples.slice(-200).join(' ') || 'none observed')
}

function startNotifications() {
    const task = $.NSTask.alloc.init
    task.launchPath = $.NSFileManager.defaultManager.currentDirectoryPath.stringByAppendingPathComponent('watch_backlight')
    const pipe = $.NSPipe.pipe
    task.standardOutput = pipe
    task.launch
    return function (start, end) {
        const data = pipe.fileHandleForReading.readDataToEndOfFile
        task.waitUntilExit
        if (task.terminationStatus !== 0) return 'DisplayServices notifications unavailable'
        return notificationTrace(ObjC.unwrap($.NSString.alloc.initWithDataEncoding(data, $.NSUTF8StringEncoding)), start, end)
    }
}

function readyEc() {
    const it = Ref()
    // EC 服务没有调用 registerService，需遍历 IOService 平面并跳过未接管的 WMI 设备。
    if ($.IORegistryCreateIterator(0, 'IOService', 1, it) !== 0) return 0
    try {
        let service
        while ((service = $.IOIteratorNext(it[0]))) {
            if ($.IOObjectConformsTo(service, 'NRedECBacklight') &&
                ObjC.unwrap($.IORegistryEntryCreateCFProperty(service, $('State'), null, 0)) === 'ready') return service
            $.IOObjectRelease(service)
        }
        return 0
    } finally {
        $.IOObjectRelease(it[0])
    }
}

function smoothingStatus(display, id) {
    const attributes = ObjC.deepUnwrap($.IORegistryEntryCreateCFProperty(display, $('IODisplayAttributes'), null, 0))
    const info = ObjC.deepUnwrap($.IODisplayCreateInfoDictionary(display, 0x400))
    const flag = dict => dict && dict.DisplayHasHardwareBrightnessSmoothing !== undefined
        ? String(dict.DisplayHasHardwareBrightnessSmoothing) : 'absent'
    return 'IORegistry smoothing=' + flag(attributes) + ', DisplayHasHardwareBrightnessSmoothing=' + flag(info) +
           ', DisplayServicesNeedsBrightnessSmoothing=' + (needsSmoothing ? Boolean(needsSmoothing(id)) : 'unavailable')
}

function run(argv) {
    const id = $.CGMainDisplayID()
    if (!$.CGDisplayIsBuiltin(id)) throw Error('Make the built-in display the main display and retry.')
    const display = $.IOServiceGetMatchingService(0, $.IOServiceMatching('AppleBacklightDisplay'))
    if (!display) throw Error('No AppleBacklightDisplay')
    let keys = 0, ec = 0
    try {
        const info = ObjC.deepUnwrap($.IODisplayCreateInfoDictionary(display, 0x400))
        if (info.DisplayVendorID !== $.CGDisplayVendorNumber(id) || info.DisplayProductID !== $.CGDisplayModelNumber(id))
            throw Error('Main display and backlight service do not match.')
        const value = Ref()
        function readBrightness() {
            if (!getBrightness || getBrightness(id, value) !== 0) return 'unavailable'
            return Number(value[0]).toFixed(5)
        }
        const params = $('IODisplayParameters')
        const read = () => ObjC.deepUnwrap($.IORegistryEntryCreateCFProperty(display, params, null, 0))
        const first = read()
        const max = first.brightness.max, linearMax = first['linear-brightness'].max
        console.log('Display ' + info.DisplayVendorID.toString(16) + ':' + info.DisplayProductID.toString(16) +
                    ', max ' + max + '/' + linearMax + ', DisplayServices ' + readBrightness())
        console.log('Start ' + smoothingStatus(display, id) + ', ambient compensation=' + ambientCompensation(id))
        ec = readyEc()
        const ecLevel = $('AppliedLevel'), levels = []
        const ecMax = ec && ObjC.unwrap($.IORegistryEntryCreateCFProperty(ec, $('Maximum'), null, 0))
        console.log(ec ? 'EC ready, maximum ' + ecMax : 'No ready EC service observed')
        keys = $.IOServiceGetMatchingService(0, $.IOServiceMatching('BrightnessKeys'))
        const received = $('BrightnessKeyReceived'), sent = $('BrightnessKeySent')
        const counter = name => keys ? ObjC.unwrap($.IORegistryEntryCreateCFProperty(keys, name, null, 0)) : undefined
        const early = $('BrightnessKeyEarly')
        const initialIn = counter(received), initialOut = counter(sent), initialEarly = counter(early)
        const tracked = Number.isFinite(initialIn) && Number.isFinite(initialOut)
        console.log(tracked ? 'BrightnessKeys repeat filter (ms) ' + counter($('BrightnessKeyRepeatMs')) +
                            ', tolerance ' + (counter($('BrightnessKeyRepeatToleranceMs')) || 0)
                            : 'BrightnessKeys counters unavailable. Display sampling only.')
        let notifications
        if (argv && argv[0] === '--notifications') {
            try { notifications = startNotifications() } catch (_) { console.log('DisplayServices notifications unavailable') }
        }
        console.log('15 s. Start at maximum. Tap down, then up within 0.5 s. Pause 2 s. Repeat three times.')
        const clock = () => Math.round($.NSProcessInfo.processInfo.systemUptime * 1000)
        const start = clock(), trace = [], events = [], readings = []
        let rx = 0, tx = 0, acceptedEarly = 0
        let previousEc
        let previous = '', peak = -1, reached = false, last = start, longest = 0, changes = 0
        while (clock() - start < 15000) {
            const incoming = tracked ? counter(received) - initialIn : 0
            const outgoing = tracked ? counter(sent) - initialOut : 0
            const adjusted = Number.isFinite(initialEarly) ? counter(early) - initialEarly : 0
            const p = read(), now = clock()
            if (!(incoming >= rx && outgoing >= tx && adjusted >= acceptedEarly))
                throw Error('BrightnessKeys counters reset or unavailable. Retry.')
            if (ec) {
                const level = ObjC.unwrap($.IORegistryEntryCreateCFProperty(ec, ecLevel, null, 0))
                if (Number.isFinite(level) && level !== previousEc && levels.length < 100)
                    levels.push((now - start) + '=' + level)
                previousEc = level
            }
            const dispatched = outgoing !== tx
            if (incoming !== rx || dispatched || adjusted !== acceptedEarly) {
                rx = incoming
                tx = outgoing
                acceptedEarly = adjusted
                if (events.length < 100) events.push((now - start) + '=' + rx + '/' + tx +
                    (Number.isFinite(initialEarly) ? '/' + acceptedEarly : ''))
            }
            const b = p.brightness.value, raw = p['linear-brightness'].value
            const pair = b + '/' + raw
            longest = Math.max(longest, now - last)
            last = now
            if ((dispatched || pair !== previous) && readings.length < 100) {
                const ds = readBrightness()
                readings.push((clock() - start) + '=' + ds)
            }
            if (pair !== previous) {
                if (previous) changes++
                if (trace.length < 100) trace.push((now - start) + '=' + pair)
                if (changes && b === max && raw === linearMax) reached = true
                peak = Math.max(peak, b)
                previous = pair
            }
            $.NSThread.sleepForTimeInterval(0.008)
        }
        const end = clock(), final = readBrightness()
        if (tracked) {
            console.log('ms=received/sent' + (Number.isFinite(initialEarly) ? '/early' : '') +
                        ' (first 100 observed counter changes)\n' + events.join(' '))
            console.log('BrightnessKeys received ' + rx + ', sent ' + tx +
                        (Number.isFinite(initialEarly) ? ', early ' + acceptedEarly : ''))
        }
        console.log('ms=brightness/linear (first 100 observed states)\n' + trace.join(' '))
        console.log('ms=DisplayServices (first 100 samples at changes)\n' + readings.join(' '))
        if (ec) console.log('ms=EC AppliedLevel (first 100 observed states)\n' + (levels.join(' ') || 'unavailable'))
        console.log('End ' + smoothingStatus(display, id))
        if (notifications) console.log(notifications(start, end))
        try { console.log(readBezel(start, end, id)) } catch (_) { console.log('Brightness logs unavailable') }
        return 'Changes ' + changes + ', longest sample gap ' + longest + ' ms, peak ' + peak +
               ', full scale after change ' + reached + ', final ' + previous + ', DisplayServices ' + final
    } finally {
        if (ec) $.IOObjectRelease(ec)
        if (keys) $.IOObjectRelease(keys)
        $.IOObjectRelease(display)
    }
}
