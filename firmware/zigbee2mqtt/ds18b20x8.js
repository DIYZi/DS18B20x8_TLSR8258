/* Zigbee2MQTT external converter for DIY&Zi "DS18B20x8"
 * (TLSR8258 / EByte E180-Z5812SP, 8 x DS18B20 on one 1-Wire bus)
 *
 * Endpoint layout (per sensor slot 1..8):
 *   EP 1,3,5,...,15 : Temperature Measurement  -> temperature_1 ... temperature_15
 *   EP 2,4,6,...,16 : On/Off "link sensor" sw  -> state_2 ... state_16
 *   EP 1,3,5,...,15 : custom cluster 0xFC00     -> rom_1 ... rom_15 (DS18B20 ROM code as text)
 *
 * The ROM code is a read-only CHAR_STR attribute the firmware serves on
 * every temperature endpoint (cluster 0xFC00, attr 0x0000); the configure
 * routine below reads it once after interview.
 */

const exposes = require('zigbee-herdsman-converters/lib/exposes');
const m = require('zigbee-herdsman-converters/lib/modernExtend');

const e = exposes.presets;
const ea = exposes.access;

let zlog = null;
try {
    zlog = require('zigbee-herdsman-converters/lib/logger').logger;
} catch (err) {
    zlog = null;
}

const SLOTS = 8;
const tempEp = (slot) => 2 * slot - 1;   /* 1,3,...,15 */
const swEp = (slot) => 2 * slot;         /* 2,4,...,16 */

/* --- custom cluster: DS18B20 ROM code as CHAR_STR ------------------- */
const romClusterExtend = () =>
    m.deviceAddCustomCluster('ds18b20Rom', {
        name: 'ds18b20Rom',
        ID: 0xfc00,
        attributes: {
            rom: {name: 'rom', ID: 0x0000, type: 0x42 /* CHAR_STR */},
        },
        commands: {},
        commandsResponse: {},
    });

/* --- fromZigbee converters ------------------------------------------ */
const fzTemperature = {
    cluster: 'msTemperatureMeasurement',
    type: ['attributeReport', 'readResponse'],
    convert: (model, msg, publish, options, meta) => {
        if (msg.data.measuredValue === undefined) return;
        const slot = (msg.endpoint.ID + 1) / 2;
        let value = msg.data.measuredValue / 100;
        /* per-sensor calibration from the "Settings (specific)" tab */
        const offset = Number(options?.[`temperature_offset_${slot}`] ?? 0);
        if (Number.isFinite(offset) && offset !== 0) {
            value = Math.round((value + offset) * 100) / 100;
        }
        return {[`temperature_${msg.endpoint.ID}`]: value};
    },
};

const fzOnOff = {
    cluster: 'genOnOff',
    type: ['attributeReport', 'readResponse'],
    convert: (model, msg, publish, options, meta) => {
        if (msg.data.onOff === undefined) return;
        return {[`id_reset_${msg.endpoint.ID / 2}`]: msg.data.onOff ? 'ON' : 'OFF'};
    },
};

const fzRom = {
    cluster: 'ds18b20Rom',
    type: ['attributeReport', 'readResponse'],
    convert: (model, msg, publish, options, meta) => {
        if (msg.data.rom === undefined) return;
        return {[`rom_${msg.endpoint.ID}`]: msg.data.rom};
    },
};

/* --- toZigbee: id_reset_N -> genOnOff on endpoint 2*N ---------------- */
const stateKeys = [];
for (let i = 1; i <= SLOTS; i++) stateKeys.push(`id_reset_${i}`);

const tzState = {
    key: stateKeys,
    convertSet: async (entity, key, value, meta) => {
        const epId = 2 * Number(key.split('_')[2]);
        const ep = meta.device.endpoints.find((x) => x.ID === epId);
        if (!ep) throw new Error(`endpoint ${epId} not found`);
        let v = value;
        if (typeof v === 'string') v = v.toUpperCase();
        if (v === 'TOGGLE') {
            await ep.command('genOnOff', 'toggle', {});
            return {state: {[key]: undefined}};
        }
        const on = v === 'ON' || v === true;
        await ep.command('genOnOff', on ? 'on' : 'off', {});
        return {state: {[key]: on ? 'ON' : 'OFF'}};
    },
};

/* --- exposes --------------------------------------------------------- */
const exposesList = [];
for (let i = 1; i <= SLOTS; i++) {
    /* order in the Z2M UI: Temperature -> ID sensor -> ID reset.
     * name "temperature_N" (slot number) -> dashboard title "Temperature N";
     * property stays temperature_1/3/.../15 (MQTT key, HA unique_id). */
    const temp = e.temperature().withProperty(`temperature_${tempEp(i)}`);
    temp.name = `temperature_${i}`;
    temp.label = `Temperature ${i}`;
    temp.withHomeAssistant({deviceClass: 'temperature', name: `Temperature ${i}`});
    exposesList.push(temp);

    /* text sensor: name drives the Z2M dashboard title, property is the MQTT key */
    exposesList.push(
        exposes.text(`ID sensor ${i}`, ea.STATE)
            .withProperty(`rom_${tempEp(i)}`)
            .withLabel(`ID sensor ${i}`)
            .withDescription(`DS18B20 ROM ID of slot ${i}`)
    );

    const linkSwitch = exposes.switch()
        .withState('state', 'toggle',
            `ID reset ${i}: turn ON to scan the 1-Wire bus and link the first free DS18B20 to slot ${i}; ` +
            `the switch turns OFF automatically after the scan`,
            ea.STATE_SET);
    linkSwitch.withLabel(`ID reset ${i}`);
    /* keep the endpoint (HA object id switch_N) but give the feature the MQTT
     * key id_reset_N so the dashboard shows "Id Reset N" instead of "State N" */
    linkSwitch.endpoint = String(swEp(i));
    linkSwitch.features[0].property = `id_reset_${i}`;
    linkSwitch.features[0].label = `ID reset ${i}`;
    exposesList.push(linkSwitch);
}

/* last expose: enter the reference thermometer reading -> all 8 channels calibrate */
exposesList.push(
    exposes.numeric('reference_temperature', ea.SET)
        .withUnit('°C')
        .withValueMin(-40)
        .withValueMax(125)
        .withValueStep(0.01)
        .withDescription('Enter the temperature measured by a calibrated reference sensor: ' +
            'all 8 channels are calibrated to this value at once (recalculates Temperature offset 1..8)')
        .withLabel('Calibrate all to reference')
);

/* --- "Settings (specific)" tab: per-sensor Z2M calibration -----------
 * These are device options (kept in configuration.yaml, applied in
 * fzTemperature when the next report comes in), like the Temperature
 * calibration option of other sensors. */
const optionsList = [];
for (let i = 1; i <= SLOTS; i++) {
    optionsList.push(
        exposes.numeric(`temperature_offset_${i}`, ea.SET)
            .withDescription(`Calibrates the temperature value of slot ${i} (absolute offset, °C), ` +
                `takes effect on the next report of the device`)
            .withLabel(`Temperature offset ${i}`)
            .withValueMin(-5)
            .withValueMax(5)
            .withValueStep(0.01)
    );
}

/* --- one-shot calibration to a reference thermometer -------------------
 * Z2M device options (Settings (specific) / configuration.yaml) store the
 * per-channel offsets; this converts a single "reference temperature" into
 * eight corrected offsets (all channels become equal to the reference). */
let z2mSettings = null;
function getZ2mSettings() {
    if (z2mSettings !== null) return z2mSettings;
    const candidates = [];
    try {
        const path = require('node:path');
        candidates.push('zigbee2mqtt/dist/util/settings.js');
        if (process.argv[1]) {
            const dir = path.dirname(process.argv[1]);
            candidates.push(path.join(dir, 'dist/util/settings.js'), path.join(dir, 'lib/util/settings.js'));
            candidates.push(path.join(dir, '..', 'dist/util/settings.js'));
        }
        if (process.cwd()) candidates.push(path.join(process.cwd(), 'dist/util/settings.js'));
        candidates.push('/app/dist/util/settings.js');
    } catch (err) {}
    for (const c of candidates) {
        try {
            const mod = require(c);
            if (mod && typeof mod.changeEntityOptions === 'function') {
                z2mSettings = mod;
                break;
            }
        } catch (err) {}
    }
    return z2mSettings;
}

const tzReferenceTemperature = {
    key: ['reference_temperature'],
    convertSet: async (entity, key, value, meta) => {
        const ref = Math.round(Number(value) * 100) / 100;
        if (!Number.isFinite(ref)) throw new Error('reference_temperature: not a number');
        const state = meta.state || {};
        const newOptions = {};
        for (let i = 1; i <= SLOTS; i++) {
            const cur = Number(state[`temperature_${tempEp(i)}`]);
            if (!Number.isFinite(cur)) continue;
            const oldOffset = Number(meta.options?.[`temperature_offset_${i}`] ?? 0) || 0;
            newOptions[`temperature_offset_${i}`] = Math.round((oldOffset + ref - cur) * 100) / 100;
        }
        if (Object.keys(newOptions).length === 0) throw new Error('no temperature values yet - wait for a report');
        const settingsMod = getZ2mSettings();
        if (settingsMod) {
            try {
                settingsMod.changeEntityOptions(meta.device.ieeeAddr, newOptions);
            } catch (err) {
                /* persist failed; still apply in memory below */
            }
        }
        Object.assign(meta.options, newOptions);
        if (meta.deviceExposesChanged) meta.deviceExposesChanged();
        return {};
    },
};

/* --- configure: ROM read + temperature reporting ----------------------
 * Default reporting: msTemperatureMeasurement.measuredValue min 30 s,
 * max 3600 s, reportable change 1.00 C. Switches (genOnOff) are NOT bound:
 * their state comes from commands/reports sent directly to the coordinator. */
const configure = async (device, coordinatorEndpoint, definition) => {
    for (let i = 1; i <= SLOTS; i++) {
        const ep = device.endpoints.find((x) => x.ID === tempEp(i));
        if (ep) {
            try {
                await ep.read('ds18b20Rom', ['rom']);
            } catch (err) {
                /* endpoint of an absent mark only; ignore */
            }
            try {
                await ep.bind('msTemperatureMeasurement', coordinatorEndpoint);
                await ep.configureReporting('msTemperatureMeasurement', [{
                    attribute: 'measuredValue',
                    minimumReportInterval: 30,
                    maximumReportInterval: 3600,
                    reportableChange: 100,
                }]);
                if (zlog) zlog.info(`DS18B20x8: temp reporting set on ep ${ep.ID}`);
            } catch (err) {
                if (zlog) zlog.warning(`DS18B20x8: temp reporting ep ${ep.ID} failed: ${err.message}`);
            }
        }
        /* switches need no reporting/binding: turn their genOnOff reporting off (max=0xFFFF) */
        const sw = device.endpoints.find((x) => x.ID === swEp(i));
        if (sw) {
            try {
                await sw.configureReporting('genOnOff', [{
                    attribute: 'onOff',
                    minimumReportInterval: 30,
                    maximumReportInterval: 0xffff,
                }]);
            } catch (err) {
                /* already off or not supported */
            }
        }
    }
};

const definition = {
    zigbeeModel: ['DS18B20x8_TLSR8258'],
    model: 'DS18B20x8_TLSR8258',
    vendor: 'DIY&Zi',
    description: '8-channel DS18B20 1-Wire temperature sensor (TLSR8258 Zigbee router)',
    icon: 'device_icons/ds18b20x8.png',
    ota: true,
    options: optionsList,
    extend: [
        romClusterExtend(),
        {
            isModernExtend: true,
            fromZigbee: [fzTemperature, fzOnOff, fzRom],
            toZigbee: [tzState, tzReferenceTemperature],
            exposes: exposesList,
            configure: [configure],
        },
    ],
};

module.exports = definition;
