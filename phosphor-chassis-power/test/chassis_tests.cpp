/**
 * Copyright © 2026 IBM Corporation
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include "chassis.hpp"
#include "chassis_power_system_interface.hpp"
#include "gpio.hpp"
#include "mock_services.hpp"
#include "temporary_file.hpp"

#include <sdbusplus/bus.hpp>

#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

using namespace phosphor::power::chassis;
using PowerSystemInputs = sdbusplus::server::xyz::openbmc_project::state::
    decorator::PowerSystemInputs;
using phosphor::power::util::TemporaryFile;

/**
 * Helper function to get a MockGpio reference from a Chassis GPIO vector.
 *
 * @param chassis Chassis object containing the GPIOs
 * @param i Index of the GPIO in the chassis vector
 * @return Reference to the MockGpio at the specified index
 */
MockGpio& getMockGpio(Chassis& chassis, size_t i)
{
    return static_cast<MockGpio&>(*(chassis.getGpios()[i]));
}

/**
 * Helper to set GPIO read expectations for presence detection.
 *
 * @param chassis Chassis containing the GPIO
 * @param value GPIO value to return (1=present, 0=absent)
 * @param prevValue Previous GPIO value
 */
void expectPresenceGpio(Chassis& chassis, int value,
                        std::optional<int> prevValue = std::nullopt)
{
    auto& gpio = getMockGpio(chassis, 0);
    EXPECT_CALL(gpio, foundLine()).WillOnce(testing::Return(true));
    EXPECT_CALL(gpio, requestRead()).WillOnce(testing::Return(true));
    EXPECT_CALL(gpio, getValue()).WillOnce(testing::Return(value));
    if (prevValue.has_value())
    {
        EXPECT_CALL(gpio, getPreviousValue())
            .WillOnce(testing::Return(*prevValue));
    }
    EXPECT_CALL(gpio, release()).Times(1);
}

/**
 * Helper to create a mock ChassisStatusMonitor and attach it to a chassis.
 *
 * @param services MockServices used to create the monitor
 * @param chassis Chassis to attach the monitor to
 * @return Pointer to the attached monitor, owned by the chassis
 */
MockChassisStatusMonitor* createMockChassisStatusMonitor(MockServices& services,
                                                         Chassis& chassis)
{
    auto monitor = services.createChassisStatusMonitor(
        0, "/xyz/openbmc_project/inventory/system/chassis",
        ChassisStatusMonitorOptions{});
    chassis.setSystemStatusMonitor(std::move(monitor));
    return static_cast<MockChassisStatusMonitor*>(
        chassis.getSystemMonitor().get());
}

/**
 * Helper to set repeated GPIO read expectations for presence detection.
 *
 * @param chassis Chassis containing the GPIO
 * @param value GPIO value to return (1=present, 0=absent)
 * @param prevValue Previous GPIO value (optional; if not set, getPreviousValue
 *                  expectation is skipped)
 */
void expectPresenceGpioRepeated(Chassis& chassis, int value,
                                std::optional<int> prevValue = std::nullopt)
{
    auto& gpio = getMockGpio(chassis, 0);
    EXPECT_CALL(gpio, foundLine()).WillRepeatedly(testing::Return(true));
    EXPECT_CALL(gpio, requestRead()).WillRepeatedly(testing::Return(true));
    EXPECT_CALL(gpio, getValue()).WillRepeatedly(testing::Return(value));
    if (prevValue.has_value())
    {
        EXPECT_CALL(gpio, getPreviousValue())
            .WillRepeatedly(testing::Return(*prevValue));
    }
    EXPECT_CALL(gpio, release()).WillRepeatedly(testing::Return());
}

/**
 * Helper to set GPIO read expectations for power-chs1-sb-fault-unlatched.
 *
 * @param chassis Chassis containing the GPIO
 * @param value GPIO value to return (1=enabled, 0=disabled)
 * @param prevValue Previous GPIO value (optional; if not set, getPreviousValue
 *                  expectation is skipped)
 */
void expectSbFaultUnLatched(Chassis& chassis, int value,
                            std::optional<int> prevValue = std::nullopt)
{
    auto& faultUnlatchedGpio = getMockGpio(chassis, 1);
    EXPECT_CALL(faultUnlatchedGpio, foundLine())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(faultUnlatchedGpio, requestRead())
        .WillOnce(testing::Return(true));
    EXPECT_CALL(faultUnlatchedGpio, getValue())
        .WillOnce(testing::Return(value));
    EXPECT_CALL(faultUnlatchedGpio, release()).Times(0);

    if (prevValue.has_value())
    {
        EXPECT_CALL(faultUnlatchedGpio, getPreviousValue())
            .WillOnce(testing::Return(*prevValue));
    }
}

/**
 * Helper to set GPIO read expectations for power-chs1-sb-fault-unlatched.
 *
 * @param chassis Chassis containing the GPIO
 * @param value GPIO value to return (1=enabled, 0=disabled)
 */
void expectSbFaultUnLatchedRepeated(Chassis& chassis, int value)
{
    auto& faultUnlatchedGpio = getMockGpio(chassis, 1);
    EXPECT_CALL(faultUnlatchedGpio, foundLine())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(faultUnlatchedGpio, requestRead())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(faultUnlatchedGpio, getValue())
        .WillRepeatedly(testing::Return(value));
    EXPECT_CALL(faultUnlatchedGpio, release()).Times(0);
}

/**
 * Helper to not expect GPIO read of power-chs1-sb-fault-unlatched.
 *
 * @param chassis Chassis containing the GPIO
 */
void unExpectSbFaultUnLatched(Chassis& chassis)
{
    auto& faultUnlatchedGpio = getMockGpio(chassis, 1);
    EXPECT_CALL(faultUnlatchedGpio, foundLine()).Times(0);
    EXPECT_CALL(faultUnlatchedGpio, requestRead()).Times(0);
    EXPECT_CALL(faultUnlatchedGpio, getValue()).Times(0);
    EXPECT_CALL(faultUnlatchedGpio, release()).Times(0);
}

/**
 * Helper to set GPIO read expectations for power-chs1-sb-fault-unlatched.
 *
 * @param chassis Chassis containing the GPIO
 * @param valueRead1 first read GPIO value to return (1=enabled, 0=disabled)
 * @param valueRead2 second read GPIO value to return (1=enabled, 0=disabled)
 */
void expectSbFaultUnLatched_read3(Chassis& chassis, int valueRead1,
                                  int valueRead2)
{
    auto& faultUnlatchedGpio = getMockGpio(chassis, 1);
    EXPECT_CALL(faultUnlatchedGpio, foundLine())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(faultUnlatchedGpio, requestRead())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(faultUnlatchedGpio, getValue())
        .WillOnce(testing::Return(valueRead1))
        .WillRepeatedly(testing::Return(valueRead2));
    EXPECT_CALL(faultUnlatchedGpio, release()).Times(0);
}

/**
 * Helper to set GPIO read expectations for power-chs1-sb-fault-latched.
 *
 * @param chassis Chassis containing the GPIO
 * @param value GPIO value to return (1=enabled, 0=disabled)
 * @param prevValue Previous GPIO value (optional; if not set, getPreviousValue
 */
void expectSbFaultLatched(Chassis& chassis, int value,
                          std::optional<int> prevValue = std::nullopt)
{
    auto& faultlatchedGpio = getMockGpio(chassis, 2);
    EXPECT_CALL(faultlatchedGpio, foundLine())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(faultlatchedGpio, requestRead())
        .WillOnce(testing::Return(true));
    EXPECT_CALL(faultlatchedGpio, getValue()).WillOnce(testing::Return(value));
    EXPECT_CALL(faultlatchedGpio, release()).Times(0);

    if (prevValue.has_value())
    {
        EXPECT_CALL(faultlatchedGpio, getPreviousValue())
            .WillOnce(testing::Return(*prevValue));
    }
}

/**
 * Helper to set GPIO read expectations for power-chs1-sb-fault-latched.
 *
 * @param chassis Chassis containing the GPIO
 * @param value GPIO value to return (1=enabled, 0=disabled)
 */
void expectSbFaultLatchedRepeated(Chassis& chassis, int value)
{
    auto& faultlatchedGpio = getMockGpio(chassis, 2);
    EXPECT_CALL(faultlatchedGpio, foundLine())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(faultlatchedGpio, requestRead())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(faultlatchedGpio, getValue())
        .WillRepeatedly(testing::Return(value));
    EXPECT_CALL(faultlatchedGpio, release()).Times(0);
}

/**
 * Helper to not expect GPIO read of power-chs1-sb-fault-latched.
 *
 * @param chassis Chassis containing the GPIO
 */
void unExpectSbFaultLatched(Chassis& chassis)
{
    auto& faultlatchedGpio = getMockGpio(chassis, 2);
    // EXPECT_CALL(faultlatchedGpio, foundLine()).Times(0);
    EXPECT_CALL(faultlatchedGpio, requestRead()).Times(0);
    EXPECT_CALL(faultlatchedGpio, getValue()).Times(0);
    EXPECT_CALL(faultlatchedGpio, release()).Times(0);
}

/**
 * Helper to set GPIO read expectations for power-chs1-sb-fault-latched.
 *
 * @param chassis Chassis containing the GPIO
 * @param valueRead1 first read GPIO value to return (1=enabled, 0=disabled)
 * @param valueRead2 second read GPIO value to return (1=enabled, 0=disabled)
 */
void expectSbFaultLatched_read3(Chassis& chassis, int valueRead1,
                                int valueRead2)
{
    auto& faultlatchedGpio = getMockGpio(chassis, 2);
    EXPECT_CALL(faultlatchedGpio, foundLine())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(faultlatchedGpio, requestRead())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(faultlatchedGpio, getValue())
        .WillOnce(testing::Return(valueRead1))
        .WillRepeatedly(testing::Return(valueRead2));
    EXPECT_CALL(faultlatchedGpio, release()).Times(0);
}

/**
 * Helper to set GPIO read expectations for reset-enable-chs1-sb-power.
 *
 * @param chassis Chassis containing the GPIO
 * @param value GPIO value to return (1=enabled, 0=disabled)
 */
void expectResetEnable(Chassis& chassis, int value)
{
    auto& resetEnableGpio = getMockGpio(chassis, 3);
    EXPECT_CALL(resetEnableGpio, foundLine())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(resetEnableGpio, requestWrite(value))
        .WillOnce(testing::Return(true));
    EXPECT_CALL(resetEnableGpio, setValue(value)).Times(1);
    EXPECT_CALL(resetEnableGpio, release()).Times(0);
}

/**
 * Helper to set GPIO read expectations for reset-enable-chs1-sb-power.
 *
 * @param chassis Chassis containing the GPIO
 * @param value GPIO value to return (1=enabled, 0=disabled)
 */
void expectResetEnableRepeated(Chassis& chassis, int value)
{
    auto& resetEnableGpio = getMockGpio(chassis, 3);
    EXPECT_CALL(resetEnableGpio, foundLine())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(resetEnableGpio, requestWrite(value))
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(resetEnableGpio, setValue(value));
    EXPECT_CALL(resetEnableGpio, release()).Times(0);
}

/**
 * Helper to set GPIO read expectations for reset-enable-chs1-sb-power.
 *
 * @param chassis Chassis containing the GPIO
 */
void unExpectResetEnable(Chassis& chassis)
{
    auto& resetEnableGpio = getMockGpio(chassis, 3);
    EXPECT_CALL(resetEnableGpio, foundLine()).Times(0);
    EXPECT_CALL(resetEnableGpio, requestWrite(testing::_)).Times(0);
    EXPECT_CALL(resetEnableGpio, setValue(testing::_)).Times(0);
    EXPECT_CALL(resetEnableGpio, release()).Times(0);
}

/**
 * Helper to set GPIO read expectations for power-chs1-sb-fault-reset.
 *
 * @param chassis Chassis containing the GPIO
 * @param value GPIO value to return (1=enabled, 0=disabled)
 */
void expectFaultReset(Chassis& chassis, int value)
{
    auto& faultResetGpio = getMockGpio(chassis, 4);
    EXPECT_CALL(faultResetGpio, foundLine())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(faultResetGpio, requestWrite(value))
        .WillOnce(testing::Return(true));
    EXPECT_CALL(faultResetGpio, setValue(value)).Times(1);
    EXPECT_CALL(faultResetGpio, release()).Times(0);
}

/**
 * Helper to set GPIO read expectations for power-chs1-sb-fault-reset.
 *
 * @param chassis Chassis containing the GPIO
 * @param value GPIO value to return (1=enabled, 0=disabled)
 */
void expectFaultResetRepeated(Chassis& chassis, int value)
{
    auto& faultResetGpio = getMockGpio(chassis, 4);
    EXPECT_CALL(faultResetGpio, foundLine())
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(faultResetGpio, requestWrite(value))
        .WillRepeatedly(testing::Return(true));
    EXPECT_CALL(faultResetGpio, setValue(value));
    EXPECT_CALL(faultResetGpio, release()).Times(0);
}

/**
 * Helper to set GPIO read expectations for power-chs1-sb-fault-reset.
 *
 * @param chassis Chassis containing the GPIO
 */
void unExpectFaultReset(Chassis& chassis)
{
    auto& faultResetGpio = getMockGpio(chassis, 4);
    EXPECT_CALL(faultResetGpio, foundLine()).Times(0);
    EXPECT_CALL(faultResetGpio, requestWrite(testing::_)).Times(0);
    EXPECT_CALL(faultResetGpio, setValue(testing::_)).Times(0);
    EXPECT_CALL(faultResetGpio, release()).Times(0);
}

/**
 * Helper to set Monitor isPoweredOn() as powered on/off
 *
 * @param chassis Chassis containing the GPIO
 * @param state bool to return (true=enabled, false=disabled)
 */
void expectChassisPowerState(Chassis& chassis, bool state)
{
    auto monitorOwner =
        std::make_unique<testing::NiceMock<MockChassisStatusMonitor>>();
    auto* mockMonitor = monitorOwner.get();
    chassis.setChassisStatusMonitor(std::move(monitorOwner));
    EXPECT_CALL(*mockMonitor, isPoweredOn()).WillOnce(testing::Return(state));
}

/**
 * Helper to Monitor isPoweredOn() is not called.
 *
 * @param chassis Chassis containing the monitor
 */
void expectNoChassisPowerCheck(Chassis& chassis)
{
    auto monitorOwner =
        std::make_unique<testing::NiceMock<MockChassisStatusMonitor>>();
    auto* mockMonitor = monitorOwner.get();
    chassis.setChassisStatusMonitor(std::move(monitorOwner));
    EXPECT_CALL(*mockMonitor, isPoweredOn()).Times(0);
}

/**
 * Helper to build a Chassis pre-wired with the five GPIOs
 *
 * GPIO layout:
 *   0 – presence-chassis1              (Input,  Low  – not-present)
 *   1 – power-chs1-sb-fault-unlatched  (Input,  Low  – no-fault)
 *   2 – power-chs1-sb-fault-latched    (Input,  Low  – no-fault)
 *   3 – reset-enable-chs1-sb-power     (Output, High)
 *   4 – power-chs1-sb-fault-reset      (Output, Low)
 *
 * @param services    MockServices instance (must outlive the returned Chassis)
 * @param tempPathOut Optional pointer to a path variable. When non-null, a
 *                    temporary presence file is created and its path is stored
 *                    in *tempPathOut so the caller can remove it afterwards.
 *                    When null (default), no presence file is created and the
 *                    Chassis is built without a presence path.
 * @return Chassis configured with or without a presence path
 */
Chassis buildChassis(MockServices& services,
                     std::filesystem::path* tempPathOut = nullptr)
{
    std::vector<std::unique_ptr<Gpio>> gpios{};

    // Index 0: presence-chassis1 disabled (not-present)
    gpios.emplace_back(services.createGPIO(
        "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

    // Index 1: power-chs1-sb-fault-unlatched disabled (no-fault)
    gpios.emplace_back(
        services.createGPIO("power-chs1-sb-fault-unlatched",
                            GpioDirection::Input, GpioPolarity::Low));

    // Index 2: power-chs1-sb-fault-latched disabled (no-fault)
    gpios.emplace_back(
        services.createGPIO("power-chs1-sb-fault-latched", GpioDirection::Input,
                            GpioPolarity::Low));

    // Index 3: reset-enable-chs1-sb-power
    gpios.emplace_back(
        services.createGPIO("reset-enable-chs1-sb-power", GpioDirection::Output,
                            GpioPolarity::High));

    // Index 4: power-chs1-sb-fault-reset
    gpios.emplace_back(services.createGPIO(
        "power-chs1-sb-fault-reset", GpioDirection::Output, GpioPolarity::Low));

    if (tempPathOut != nullptr)
    {
        return Chassis{1, services, tempPathOut->string(), std::move(gpios)};
    }
    else
    {
        return Chassis{1, services, std::nullopt, std::move(gpios)};
    }
}

/**
 * Optional default values for each GPIO created by buildChassis().
 *
 * Each field corresponds to the GPIO at the matching index:
 *   0 – presence-chassis1              (0 = not-present, 1 = present)
 *   1 – power-chs1-sb-fault-unlatched  (0 = disabled/no-fault,
 *                                       1 = enabled/fault)
 *   2 – power-chs1-sb-fault-latched    (0 = disabled/no-fault,
 *                                       1 = enabled/fault)
 *
 * Fault GPIO values use semantic polarity (1 = fault active).  buildChassis()
 * automatically inverts them to the active-Low GPIO defaultValue
 * (fault-active → signal-Low → defaultValue 0).
 *
 * Leave a field as std::nullopt to create the GPIO without a default value.
 */
struct ChassisGpioValues
{
    std::optional<uint8_t> presence{std::nullopt};       // index 0
    std::optional<uint8_t> faultUnlatched{std::nullopt}; // index 1
    std::optional<uint8_t> faultLatched{std::nullopt};   // index 2
};

class ChassisTests : public ::testing::Test
{
  public:
    /**
     * Constructor.
     *
     * Creates the D-Bus bus object needed for some Chassis methods.
     */
    ChassisTests() : bus{sdbusplus::bus::new_default()} {}

  protected:
    /**
     * D-Bus bus object.
     */
    sdbusplus::bus_t bus;
};

TEST_F(ChassisTests, Constructor)
{
    // Test where works: Only required parameters are specified
    {
        MockServices services{};
        Chassis chassis{2, services};
        EXPECT_EQ(chassis.getNumber(), 2);
        EXPECT_EQ(chassis.getGpios().size(), 0);
        EXPECT_FALSE(chassis.getPresencePath().has_value());
    }

    // Test where fails: Invalid chassis number < 1
    try
    {
        MockServices services{};
        Chassis chassis{0, services};
        ADD_FAILURE() << "Should not have reached this line.";
    }
    catch (const std::invalid_argument& e)
    {
        EXPECT_STREQ(e.what(), "Invalid chassis number: 0");
    }
    catch (...)
    {
        ADD_FAILURE() << "Should not have caught exception.";
    }
}

TEST_F(ChassisTests, GetPresencePath)
{
    // Test where works: Only PresencePath specified with Absolute path
    {
        MockServices services{};
        Chassis chassis{1, services, "/dev/i2c-359"};
        EXPECT_EQ(chassis.getNumber(), 1);
        EXPECT_EQ(chassis.getPresencePath(), "/dev/i2c-359");
    }
}

TEST_F(ChassisTests, GetPresenceFromPath)
{
    // No presencePath configured — returns nullopt, no side effect
    {
        MockServices services{};
        Chassis chassis{1, services};

        auto result = chassis.getPresenceFromPath();
        EXPECT_FALSE(result.has_value());
    }

    // presencePath set, file exists — returns true and updates cached value
    {
        TemporaryFile tempFile{};

        MockServices services{};
        Chassis chassis{1, services, tempFile.getPath().string()};

        auto result = chassis.getPresenceFromPath();
        EXPECT_TRUE(result.has_value());
        EXPECT_TRUE(result.value());
    }

    // presencePath set, file does not exist — returns false and updates cached
    // value
    {
        MockServices services{};
        Chassis chassis{1, services, "test_presence_not_exists"};

        auto result = chassis.getPresenceFromPath();
        EXPECT_TRUE(result.has_value());
        EXPECT_FALSE(result.value());
    }

    // presencePath set, file exists then removed — cached value updates on
    // each call
    {
        TemporaryFile tempFile{};

        MockServices services{};
        Chassis chassis{1, services, tempFile.getPath().string()};

        EXPECT_TRUE(chassis.getPresenceFromPath().value());

        tempFile.remove();

        EXPECT_FALSE(chassis.getPresenceFromPath().value());
    }
}

TEST_F(ChassisTests, GetNumber)
{
    // Test where only required parameter (number as int) is specified
    {
        MockServices services{};
        Chassis chassis{1, services};
        EXPECT_EQ(chassis.getNumber(), 1);
    }

    // Test where only required parameter (number as hex) is specified
    {
        MockServices services{};
        Chassis chassis{0xa, services};
        EXPECT_EQ(chassis.getNumber(), 10);
    }
}

TEST_F(ChassisTests, getGpios)
{
    // Test where no GPIOs were specified in constructor
    {
        MockServices services{};
        Chassis chassis{2, services};
        EXPECT_EQ(chassis.getGpios().size(), 0);
    }

    // Test where GPIOs were specified in constructor (without default values)
    {
        // Create vector of Gpio objects
        std::vector<std::unique_ptr<Gpio>> gpios{};
        MockServices services{};

        gpios.emplace_back(services.createGPIO(
            "GpioName_1", GpioDirection::Input, GpioPolarity::High));

        gpios.emplace_back(services.createGPIO(
            "GpioName_2", GpioDirection::Input, GpioPolarity::Low));

        gpios.emplace_back(services.createGPIO(
            "GpioName_3", GpioDirection::Output, GpioPolarity::High));

        // Create Chassis
        Chassis chassis{1, services, std::nullopt, std::move(gpios)};

        // Verify the number of gpios
        const auto& chassisGpios = chassis.getGpios();
        EXPECT_EQ(chassisGpios.size(), 3);

        // Verify each GPIO's properties (no default values)
        EXPECT_EQ(chassisGpios[0]->getName(), "GpioName_1");
        EXPECT_EQ(chassisGpios[0]->getDirection(), GpioDirection::Input);
        EXPECT_EQ(chassisGpios[0]->getPolarity(), GpioPolarity::High);
        EXPECT_FALSE(chassisGpios[0]->getDefaultValue().has_value());

        EXPECT_EQ(chassisGpios[1]->getName(), "GpioName_2");
        EXPECT_EQ(chassisGpios[1]->getDirection(), GpioDirection::Input);
        EXPECT_EQ(chassisGpios[1]->getPolarity(), GpioPolarity::Low);
        EXPECT_FALSE(chassisGpios[1]->getDefaultValue().has_value());

        EXPECT_EQ(chassisGpios[2]->getName(), "GpioName_3");
        EXPECT_EQ(chassisGpios[2]->getDirection(), GpioDirection::Output);
        EXPECT_EQ(chassisGpios[2]->getPolarity(), GpioPolarity::High);
        EXPECT_FALSE(chassisGpios[2]->getDefaultValue().has_value());
    }

    // Test where GPIOs with default values were specified in constructor
    {
        // Create vector of Gpio objects with default values
        std::vector<std::unique_ptr<Gpio>> gpios{};
        MockServices services{};

        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low, 0));

        gpios.emplace_back(
            services.createGPIO("power-fault-unlatched", GpioDirection::Input,
                                GpioPolarity::Low, 1));

        gpios.emplace_back(services.createGPIO(
            "power-fault-reset", GpioDirection::Output, GpioPolarity::Low));

        // Create Chassis
        Chassis chassis{2, services, "/dev/i2c-259", std::move(gpios)};

        // Verify the number of gpios
        const auto& chassisGpios = chassis.getGpios();
        EXPECT_EQ(chassisGpios.size(), 3);

        // Verify GPIO with default Low
        EXPECT_EQ(chassisGpios[0]->getName(), "presence-chassis1");
        EXPECT_EQ(chassisGpios[0]->getDirection(), GpioDirection::Input);
        EXPECT_EQ(chassisGpios[0]->getPolarity(), GpioPolarity::Low);
        EXPECT_TRUE(chassisGpios[0]->getDefaultValue().has_value());
        EXPECT_EQ(chassisGpios[0]->getDefaultValue().value(), 0);

        // Verify GPIO with default High
        EXPECT_EQ(chassisGpios[1]->getName(), "power-fault-unlatched");
        EXPECT_EQ(chassisGpios[1]->getDirection(), GpioDirection::Input);
        EXPECT_EQ(chassisGpios[1]->getPolarity(), GpioPolarity::Low);
        EXPECT_TRUE(chassisGpios[1]->getDefaultValue().has_value());
        EXPECT_EQ(chassisGpios[1]->getDefaultValue().value(), 1);

        // Verify GPIO without default
        EXPECT_EQ(chassisGpios[2]->getName(), "power-fault-reset");
        EXPECT_EQ(chassisGpios[2]->getDirection(), GpioDirection::Output);
        EXPECT_EQ(chassisGpios[2]->getPolarity(), GpioPolarity::Low);
        EXPECT_FALSE(chassisGpios[2]->getDefaultValue().has_value());
    }
}

TEST_F(ChassisTests, GetPowerSystemInputsInterface)
{
    // Test where interface has not been set
    {
        MockServices services{};
        Chassis chassis{1, services};
        EXPECT_EQ(chassis.getPowerSystemInputsInterface(), nullptr);
    }

    // Test where interface has been set to Good
    {
        MockServices services{};
        Chassis chassis{1, services};

        chassis.initializePowerSystemInputsInterface(
            PowerSystemInputs::Status::Good);

        // Verify interface was set and has correct status
        EXPECT_NE(chassis.getPowerSystemInputsInterface(), nullptr);
        EXPECT_EQ(chassis.getPowerSystemInputsInterface()->status(),
                  PowerSystemInputs::Status::Good);
    }
}

TEST_F(ChassisTests, InitializePowerSystemInputsInterface)
{
    // Test setting interface successfully with Good status
    {
        MockServices services{};
        Chassis chassis{1, services};

        bool result = chassis.initializePowerSystemInputsInterface(
            PowerSystemInputs::Status::Good);

        EXPECT_TRUE(result);
        EXPECT_NE(chassis.getPowerSystemInputsInterface(), nullptr);
        EXPECT_EQ(chassis.getPowerSystemInputsInterface()->status(),
                  PowerSystemInputs::Status::Good);
    }

    // Test setting interface successfully with Fault status
    {
        MockServices services{};
        Chassis chassis{1, services};

        bool result = chassis.initializePowerSystemInputsInterface(
            PowerSystemInputs::Status::Fault);

        EXPECT_TRUE(result);
        EXPECT_NE(chassis.getPowerSystemInputsInterface(), nullptr);
        EXPECT_EQ(chassis.getPowerSystemInputsInterface()->status(),
                  PowerSystemInputs::Status::Fault);
    }
}

TEST_F(ChassisTests, SetPowerSystemInputsStatus)
{
    // Test where interface not created, initialized to Fault.
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-unlatched",
                                GpioDirection::Input, GpioPolarity::Low));
        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        chassis.initializePresence();
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillOnce(testing::Throw(std::runtime_error("No previous value")));

        EXPECT_EQ(chassis.getPowerSystemInputsInterface(), nullptr);

        chassis.monitor();

        EXPECT_NE(chassis.getPowerSystemInputsInterface(), nullptr);
        EXPECT_EQ(chassis.getPowerSystemInputsInterface()->status(),
                  PowerSystemInputs::Status::Fault);
        EXPECT_EQ(chassis.getFaultUnlatchedValue(), 1);
    }

    // Test where interface not created, initialized to Good.
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-unlatched",
                                GpioDirection::Input, GpioPolarity::Low));
        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        chassis.initializePresence();
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Return(0));
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillOnce(testing::Throw(std::runtime_error("No previous value")));

        EXPECT_EQ(chassis.getPowerSystemInputsInterface(), nullptr);

        chassis.monitor();

        EXPECT_NE(chassis.getPowerSystemInputsInterface(), nullptr);
        EXPECT_EQ(chassis.getPowerSystemInputsInterface()->status(),
                  PowerSystemInputs::Status::Good);
        EXPECT_EQ(chassis.getFaultUnlatchedValue(), 0);
    }

    // Test where interface is already initialized, and status updated
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-unlatched",
                                GpioDirection::Input, GpioPolarity::Low));
        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        chassis.initializePresence();
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        chassis.initializePowerSystemInputsInterface(
            PowerSystemInputs::Status::Good);
        const auto* firstIface = chassis.getPowerSystemInputsInterface().get();

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillOnce(testing::Throw(std::runtime_error("No previous value")));

        chassis.monitor();

        // Same interface object, status updated to Fault
        EXPECT_EQ(chassis.getPowerSystemInputsInterface().get(), firstIface);
        EXPECT_EQ(chassis.getPowerSystemInputsInterface()->status(),
                  PowerSystemInputs::Status::Fault);
    }
}

TEST_F(ChassisTests, Monitor)
{
    // Test where no GPIOs configured
    {
        MockServices services{};
        Chassis chassis{1, services};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));
        chassis.monitor();
    }

    // Test where GPIO line not found
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(false));
        EXPECT_CALL(getMockGpio(chassis, 0), findLine())
            .WillOnce(testing::Return(true));

        chassis.monitor();
    }

    // Test where requestRead fails
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillOnce(testing::Return(false));

        chassis.monitor();

        EXPECT_FALSE(chassis.getPresenceGPIOValue().has_value());
    }

    // Test monitoring all three GPIO types in one pass
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};

        // Add presence GPIO
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        // Add fault-latched GPIO
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-latched",
                                GpioDirection::Input, GpioPolarity::Low));

        // Add fault-unlatched GPIO
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-unlatched",
                                GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        chassis.initializePresence();
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        // Setup expectations for presence GPIO
        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillOnce(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 0), release()).Times(1);

        // Setup expectations for fault-latched GPIO
        EXPECT_CALL(getMockGpio(chassis, 1), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 1), requestRead())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 1), getValue())
            .WillOnce(testing::Return(0));
        EXPECT_CALL(getMockGpio(chassis, 1), getPreviousValue())
            .WillOnce(testing::Return(0));

        // Setup expectations for fault-unlatched GPIO
        EXPECT_CALL(getMockGpio(chassis, 2), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 2), requestRead())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 2), getValue())
            .WillOnce(testing::Return(0));
        EXPECT_CALL(getMockGpio(chassis, 2), getPreviousValue())
            .WillOnce(testing::Return(0));

        chassis.monitor();

        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);
        EXPECT_EQ(chassis.getFaultLatchedValue(), 0);
        EXPECT_EQ(chassis.getFaultUnlatchedValue(), 0);
    }

    // Test fault-unlatched GPIO is ignored when chassis is not present
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};

        // Add fault-unlatched GPIO only; presenceValue defaults to false
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-unlatched",
                                GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true));
        // requestRead should not be called when chassis is not present
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead()).Times(0);

        chassis.monitor();

        EXPECT_EQ(chassis.getFaultUnlatchedValue(), std::nullopt);
    }

    // Test that monitor() skips GPIO access when isSystemAvailable() returns
    // false
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(false));

        // No GPIO methods should be called when chassis is not available
        EXPECT_CALL(getMockGpio(chassis, 0), foundLine()).Times(0);

        chassis.monitor();

        EXPECT_FALSE(chassis.getPresenceGPIOValue().has_value());
    }

    // Test that monitor() resumes GPIO access after availability returns true
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        auto* mockMonitor = createMockChassisStatusMonitor(services, chassis);

        // Unavailable on the first monitor() call, available on the second
        EXPECT_CALL(*mockMonitor, isAvailable())
            .WillOnce(testing::Return(false))
            .WillOnce(testing::Return(true));

        // GPIO is only accessed on the second monitor() call
        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillOnce(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 0), release()).Times(1);

        // Not available: GPIO is not accessed
        chassis.monitor();
        EXPECT_FALSE(chassis.getPresenceGPIOValue().has_value());

        // Available: GPIO is read
        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);
    }
}

TEST_F(ChassisTests, gpioValueChanged)
{
    // Test where previous value fails
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};

        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        // Get reference to mock GPIO
        MockGpio& mockGpio = getMockGpio(chassis, 0);

        // Setup expectations for GPIO operations
        EXPECT_CALL(mockGpio, foundLine()).WillOnce(testing::Return(true));
        EXPECT_CALL(mockGpio, requestRead()).WillOnce(testing::Return(true));
        EXPECT_CALL(mockGpio, getValue()).WillOnce(testing::Return(1));
        EXPECT_CALL(mockGpio, getPreviousValue())
            .WillOnce(testing::Throw(std::runtime_error("No previous value")));
        EXPECT_CALL(mockGpio, release()).Times(1);

        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);
    }

    // Test where getValue fails on first read
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};

        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        // Get reference to mock GPIO
        MockGpio& mockGpio = getMockGpio(chassis, 0);

        // Setup expectations for GPIO operations
        EXPECT_CALL(mockGpio, foundLine()).WillOnce(testing::Return(true));
        EXPECT_CALL(mockGpio, requestRead()).WillOnce(testing::Return(true));
        EXPECT_CALL(mockGpio, getValue())
            .WillOnce(
                testing::Throw(std::runtime_error("Failed to read value")));
        EXPECT_CALL(mockGpio, release()).Times(1);
        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), std::nullopt);
    }

    // Test where getValue fails, after successful reads
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};

        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        // Get reference to mock GPIO
        MockGpio& mockGpio = getMockGpio(chassis, 0);

        // Setup expectations for 2 monitor() calls
        EXPECT_CALL(mockGpio, foundLine())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(mockGpio, requestRead())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(mockGpio, getValue())
            .WillOnce(testing::Return(0)) // First call succeeds
            .WillOnce(testing::Throw(
                std::runtime_error("Failed to read value"))); // Second fails
        EXPECT_CALL(mockGpio, getPreviousValue()).WillOnce(testing::Return(0));
        EXPECT_CALL(mockGpio, release()).Times(2);

        chassis.monitor();
        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 0);
    }

    // Test where value matches previousValue
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};

        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillOnce(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 0), release()).Times(1);

        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);
    }

    // Test where value != previousValue
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};

        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        // Setup expectations for 2 monitor() calls
        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Return(0))  // First call
            .WillOnce(testing::Return(1)); // Second call
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .Times(2)
            .WillRepeatedly(testing::Return(0));
        EXPECT_CALL(getMockGpio(chassis, 0), release()).Times(2);

        chassis.monitor();
        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 0);
    }

    // Test where value changes on second read and is accepted on the third read
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};

        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        // Setup expectations for 3 monitor() calls
        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Return(0))        // First call
            .WillRepeatedly(testing::Return(1)); // Second and third calls
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillOnce(testing::Return(0))        // First call
            .WillOnce(testing::Return(0))        // Second call
            .WillOnce(testing::Return(1));       // Third call
        EXPECT_CALL(getMockGpio(chassis, 0), release()).Times(3);

        chassis.monitor();

        EXPECT_EQ(chassis.getPresenceGPIOValue(), 0);

        chassis.monitor();

        EXPECT_EQ(chassis.getPresenceGPIOValue(), 0);

        chassis.monitor();

        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);
    }
}

TEST_F(ChassisTests, HandlePresenceChange)
{
    using ::testing::_;

    // GPIO ON and Presence path exists
    {
        TemporaryFile tempFile{};

        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, tempFile.getPath().string(),
                        std::move(gpios)};

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        expectPresenceGpio(chassis, 1, 1);

        // Monitor to update GPIO value and handle presence change
        chassis.monitor();

        // Verify chassis is present
        EXPECT_TRUE(chassis.getPresenceValue());
    }

    // GPIO off and Presence path exists, system off
    {
        TemporaryFile tempFile{};

        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, tempFile.getPath().string(),
                        std::move(gpios)};

        chassis.initializePresence();

        auto* mockMonitor = createMockChassisStatusMonitor(services, chassis);
        EXPECT_CALL(*mockMonitor, isAvailable())
            .WillRepeatedly(testing::Return(true));

        expectPresenceGpio(chassis, 0, 0);

        EXPECT_CALL(*mockMonitor, getPowerGood()).WillOnce(testing::Return(0));

        EXPECT_CALL(services, logError).Times(0);

        // Monitor to update GPIO value and handle presence change
        chassis.monitor();

        // Verify chassis is present
        EXPECT_TRUE(chassis.getPresenceValue());
    }

    // GPIO off, Presence path exists, system on
    {
        TemporaryFile tempFile{};

        MockServices services{};

        std::vector<std::unique_ptr<Gpio>> gpios{};

        // Index 0: presence-chassis1 disabled (not-present)
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        // Index 1: power-chs1-sb-fault-unlatched disabled (no-fault)
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-unlatched",
                                GpioDirection::Input, GpioPolarity::Low));

        // Index 2: power-chs1-sb-fault-latched disabled (no-fault)
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-latched",
                                GpioDirection::Input, GpioPolarity::Low));

        // Index 3: reset-enable-chs1-sb-power
        gpios.emplace_back(
            services.createGPIO("reset-enable-chs1-sb-power",
                                GpioDirection::Output, GpioPolarity::High));

        // Index 4: power-chs1-sb-fault-reset
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-reset",
                                GpioDirection::Output, GpioPolarity::Low));

        Chassis chassis{1, services, tempFile.getPath().string(),
                        std::move(gpios)};

        auto* mockMonitor = createMockChassisStatusMonitor(services, chassis);
        EXPECT_CALL(*mockMonitor, isAvailable())
            .WillRepeatedly(testing::Return(true));

        chassis.initializePresence();

        expectResetEnable(chassis, 0);
        expectFaultReset(chassis, 1);

        expectPresenceGpioRepeated(chassis, 0, 0);

        EXPECT_CALL(*mockMonitor, getPowerGood()).WillOnce(testing::Return(1));

        EXPECT_CALL(services, logError("xyz.openbmc_project.Power.Chassis."
                                       "PresentDetection.Incorrect",
                                       Entry::Level::Error, _))
            .Times(1);
        chassis.monitor();
        chassis.monitor();

        EXPECT_EQ(chassis.getPresenceGPIOValue(), 0);
        EXPECT_TRUE(chassis.getPresenceValue());
    }

    // GPIO on and Presence path not defined
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        expectPresenceGpio(chassis, 1, 1);

        EXPECT_CALL(services, logError).Times(0);

        chassis.monitor();

        EXPECT_TRUE(chassis.getPresenceValue());
    }

    // GPIO off, Presence path not defined, not previously present — no PEL
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        expectPresenceGpio(chassis, 0, 0);

        EXPECT_CALL(services, logError).Times(0);

        chassis.monitor();

        EXPECT_FALSE(chassis.getPresenceValue());
    }

    // GPIO off and Presence Path not specified, system off
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};

        chassis.initializePresence();

        auto* mockMonitor = createMockChassisStatusMonitor(services, chassis);
        EXPECT_CALL(*mockMonitor, isAvailable())
            .WillRepeatedly(testing::Return(true));

        expectPresenceGpio(chassis, 0, 0);

        EXPECT_CALL(*mockMonitor, getPowerGood())
            .WillRepeatedly(testing::Return(0));

        EXPECT_CALL(services, logError).Times(0);

        // Monitor to update GPIO value and handle presence change
        chassis.monitor();

        // Verify chassis is absent
        EXPECT_FALSE(chassis.getPresenceValue());
    }

    // GPIO off and Presence Path not specified, system on
    {
        MockServices services{};

        Chassis chassis = buildChassis(services);

        auto* mockMonitor = createMockChassisStatusMonitor(services, chassis);
        EXPECT_CALL(*mockMonitor, isAvailable())
            .WillRepeatedly(testing::Return(true));

        chassis.initializePresence();

        expectResetEnable(chassis, 0);
        expectFaultReset(chassis, 1);

        expectPresenceGpioRepeated(chassis, 0, 0);
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillOnce(testing::Return(1))
            .WillOnce(testing::Return(0));

        EXPECT_CALL(*mockMonitor, getPowerGood())
            .WillRepeatedly(testing::Return(1));
        EXPECT_CALL(
            services,
            logError(
                "xyz.openbmc_project.Power.Chassis.Missing.ShouldBePresent",
                Entry::Level::Error, _))
            .Times(1);

        chassis.monitor();
        chassis.monitor();

        EXPECT_EQ(chassis.getPresenceGPIOValue(), 0);
        EXPECT_FALSE(chassis.getPresenceValue());
    }

    // GPIO On and Presence path missing
    {
        MockServices services{};

        auto tempPath =
            std::filesystem::temp_directory_path() / "test_presence";

        std::filesystem::remove(tempPath);

        Chassis chassis = buildChassis(services, &tempPath);

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        expectPresenceGpio(chassis, 1, 1);

        // Monitor to update GPIO value and handle presence change
        chassis.monitor();

        // Verify chassis is present (GPIO says present)
        EXPECT_TRUE(chassis.getPresenceValue());

        std::filesystem::remove(tempPath);
    }

    // GPIO off and Presence path missing, not previously present — no PEL
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        auto tempPath =
            std::filesystem::temp_directory_path() / "test_presence_off";
        std::filesystem::remove(tempPath);

        Chassis chassis{1, services, tempPath.string(), std::move(gpios)};

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        expectPresenceGpio(chassis, 0, 0);

        EXPECT_CALL(services, logError).Times(0);

        chassis.monitor();

        EXPECT_FALSE(chassis.getPresenceValue());
    }

    // GPIO off and Presence path missing, system off — both defined and false
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        auto tempPath =
            std::filesystem::temp_directory_path() / "test_presence_off";
        std::filesystem::remove(tempPath);

        Chassis chassis{1, services, tempPath.string(), std::move(gpios)};

        chassis.initializePresence();

        auto* mockMonitor = createMockChassisStatusMonitor(services, chassis);
        EXPECT_CALL(*mockMonitor, isAvailable())
            .WillRepeatedly(testing::Return(true));

        expectPresenceGpio(chassis, 0, 0);

        EXPECT_CALL(*mockMonitor, getPowerGood())
            .WillRepeatedly(testing::Return(0));

        EXPECT_CALL(services, logError).Times(0);

        chassis.monitor();

        EXPECT_FALSE(chassis.getPresenceValue());
    }

    // GPIO off and Presence path missing, system on — both defined and
    // false, PEL logged
    {
        MockServices services{};

        auto tempPath =
            std::filesystem::temp_directory_path() / "test_presence_off";
        std::filesystem::remove(tempPath);

        Chassis chassis = buildChassis(services, &tempPath);

        chassis.initializePresence();

        auto* mockMonitor = createMockChassisStatusMonitor(services, chassis);
        EXPECT_CALL(*mockMonitor, isAvailable())
            .WillRepeatedly(testing::Return(true));

        expectPresenceGpio(chassis, 0, 0);

        expectResetEnable(chassis, 0);
        expectFaultReset(chassis, 1);

        EXPECT_CALL(*mockMonitor, getPowerGood())
            .WillRepeatedly(testing::Return(1));

        EXPECT_CALL(
            services,
            logError(
                "xyz.openbmc_project.Power.Chassis.Missing.ShouldBePresent",
                Entry::Level::Error, _))
            .Times(1);

        chassis.monitor();

        EXPECT_FALSE(chassis.getPresenceValue());
    }

    // GPIO read failure, Presence path not specified, not previously present —
    // no PEL
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Throw(std::runtime_error("GPIO read failure")));
        EXPECT_CALL(getMockGpio(chassis, 0), release())
            .WillOnce(testing::Return());

        EXPECT_CALL(services, logError).Times(0);

        chassis.monitor();

        EXPECT_FALSE(chassis.getPresenceValue());
    }

    // GPIO read failure, Presence path exists, system off
    {
        TemporaryFile tempFile{};

        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, tempFile.getPath().string(),
                        std::move(gpios)};

        auto* mockMonitor = createMockChassisStatusMonitor(services, chassis);
        EXPECT_CALL(*mockMonitor, isAvailable())
            .WillRepeatedly(testing::Return(true));

        chassis.initializePresence();

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillRepeatedly(
                testing::Throw(std::runtime_error("GPIO read failure")));
        EXPECT_CALL(getMockGpio(chassis, 0), release())
            .WillRepeatedly(testing::Return());

        EXPECT_CALL(*mockMonitor, getPowerGood())
            .WillRepeatedly(testing::Return(0));

        EXPECT_CALL(services, logError).Times(0);

        chassis.monitor();

        EXPECT_TRUE(chassis.getPresenceValue());
    }

    // GPIO read failure, Presence path not specified, system off
    {
        MockServices services{};
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};

        auto* mockMonitor = createMockChassisStatusMonitor(services, chassis);
        EXPECT_CALL(*mockMonitor, isAvailable())
            .WillRepeatedly(testing::Return(true));

        chassis.initializePresence();

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Throw(std::runtime_error("GPIO read failure")));
        EXPECT_CALL(getMockGpio(chassis, 0), release())
            .WillOnce(testing::Return());

        EXPECT_CALL(*mockMonitor, getPowerGood())
            .WillRepeatedly(testing::Return(0));

        EXPECT_CALL(services, logError).Times(0);

        chassis.monitor();

        EXPECT_FALSE(chassis.getPresenceValue());
    }

    // No GPIO configured, presence path exists — chassis becomes present
    {
        TemporaryFile tempFile{};

        MockServices services{};
        Chassis chassis{1, services, tempFile.getPath().string()};

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        chassis.monitor();

        EXPECT_TRUE(chassis.getPresenceValue());
    }

    // No GPIO configured, presence path absent, system off — chassis absent
    {
        auto missingPath = std::filesystem::temp_directory_path() / "test";
        std::filesystem::remove(missingPath);

        MockServices services{};
        Chassis chassis{1, services, missingPath.string()};

        chassis.initializePresence();

        auto* mockMonitor = createMockChassisStatusMonitor(services, chassis);
        EXPECT_CALL(*mockMonitor, isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(*mockMonitor, getPowerGood()).WillOnce(testing::Return(0));

        EXPECT_CALL(services, logError).Times(0);

        chassis.monitor();

        EXPECT_FALSE(chassis.getPresenceValue());
    }

    // No GPIO configured, presence path absent — chassis absent,
    // not previously present don't log PEL
    {
        auto missingPath = std::filesystem::temp_directory_path() / "test";
        std::filesystem::remove(missingPath);

        MockServices services{};
        Chassis chassis{1, services, missingPath.string()};

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(services, logError).Times(0);

        chassis.monitor();

        EXPECT_FALSE(chassis.getPresenceValue());
    }

    // No GPIO configured, presence path absent, system on — chassis
    // absent log PEL
    {
        auto missingPath = std::filesystem::temp_directory_path() / "test";
        std::filesystem::remove(missingPath);

        MockServices services{};

        std::vector<std::unique_ptr<Gpio>> gpios{};

        // Index 0: presence-chassis1 not declared so no present.
        gpios.emplace_back(services.createGPIO(
            "test_presence_off", GpioDirection::Output, GpioPolarity::Low));

        // Index 1: power-chs1-sb-fault-unlatched disabled (no-fault)
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-unlatched",
                                GpioDirection::Input, GpioPolarity::Low));

        // Index 2: power-chs1-sb-fault-latched disabled (no-fault)
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-latched",
                                GpioDirection::Input, GpioPolarity::Low));

        // Index 3: reset-enable-chs1-sb-power
        gpios.emplace_back(
            services.createGPIO("reset-enable-chs1-sb-power",
                                GpioDirection::Output, GpioPolarity::High));

        // Index 4: power-chs1-sb-fault-reset
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-reset",
                                GpioDirection::Output, GpioPolarity::Low));

        Chassis chassis{1, services, missingPath.string(), std::move(gpios)};

        chassis.initializePresence();

        expectResetEnable(chassis, 0);
        expectFaultReset(chassis, 1);

        auto* mockMonitor = createMockChassisStatusMonitor(services, chassis);
        EXPECT_CALL(*mockMonitor, isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(*mockMonitor, getPowerGood()).WillOnce(testing::Return(1));

        EXPECT_CALL(
            services,
            logError(
                "xyz.openbmc_project.Power.Chassis.Missing.ShouldBePresent",
                Entry::Level::Error, _))
            .Times(1);

        chassis.monitor();

        EXPECT_FALSE(chassis.getPresenceValue());
    }

    // No GPIO configured, presence path disappears while system is on —
    // chassis becomes absent and PEL logged
    {
        TemporaryFile tempFile{};

        MockServices services{};

        std::vector<std::unique_ptr<Gpio>> gpios{};

        // Index 0: presence-chassis1 not declared so no present.
        gpios.emplace_back(services.createGPIO(
            "test_presence_off", GpioDirection::Output, GpioPolarity::Low));

        // Index 1: power-chs1-sb-fault-unlatched disabled (no-fault)
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-unlatched",
                                GpioDirection::Input, GpioPolarity::Low));

        // Index 2: power-chs1-sb-fault-latched disabled (no-fault)
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-latched",
                                GpioDirection::Input, GpioPolarity::Low));

        // Index 3: reset-enable-chs1-sb-power
        gpios.emplace_back(
            services.createGPIO("reset-enable-chs1-sb-power",
                                GpioDirection::Output, GpioPolarity::High));

        // Index 4: power-chs1-sb-fault-reset
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-reset",
                                GpioDirection::Output, GpioPolarity::Low));

        Chassis chassis{1, services, tempFile.getPath().string(),
                        std::move(gpios)};

        auto* mockMonitor = createMockChassisStatusMonitor(services, chassis);
        EXPECT_CALL(*mockMonitor, isAvailable())
            .WillRepeatedly(testing::Return(true));

        // First monitor: path present → chassis becomes present
        chassis.monitor();
        ASSERT_TRUE(chassis.getPresenceValue());

        // Simulate path disappearing
        tempFile.remove();

        expectResetEnable(chassis, 0);
        expectFaultReset(chassis, 1);

        EXPECT_CALL(*mockMonitor, getPowerGood()).WillOnce(testing::Return(1));

        EXPECT_CALL(
            services,
            logError(
                "xyz.openbmc_project.Power.Chassis.Missing.ShouldBePresent",
                Entry::Level::Error, _))
            .Times(1);

        // Second monitor: path gone → chassis absent, PEL fired
        chassis.monitor();

        EXPECT_FALSE(chassis.getPresenceValue());
    }
}

TEST_F(ChassisTests, CheckLatchedFault)
{
    // Test where fault-latched GPIO has not yet been read; fault is detected
    // on the next monitor tick
    {
        MockServices services;
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-latched",
                                GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillOnce(testing::Return(1));

        EXPECT_CALL(
            services,
            logError(
                "xyz.openbmc_project.Power.BMC.Reset.ChassisPreviouslyLostPower",
                Entry::Level::Error, testing::_))
            .Times(1);

        chassis.startLatchedFaultCheck();
        chassis.monitor();
    }

    // Test where fault-latched value is 0, no fault action taken
    {
        MockServices services;
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-latched",
                                GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        // Prime the cached value to 0 via monitor()
        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Return(0));
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillOnce(testing::Return(0));

        EXPECT_CALL(services, logError).Times(0);

        chassis.monitor();
        ASSERT_EQ(chassis.getFaultLatchedValue(), 0);
        chassis.startLatchedFaultCheck();
    }

    // Test where fault-latched value is 1, calls handleLatchedFault
    {
        MockServices services;
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-latched",
                                GpioDirection::Input, GpioPolarity::Low));
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-reset",
                                GpioDirection::Output, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillOnce(testing::Return(1));
        chassis.monitor();
        ASSERT_EQ(chassis.getFaultLatchedValue(), 1);

        // fault-reset is driven high and left asserted, not cleared/released
        EXPECT_CALL(getMockGpio(chassis, 1), foundLine())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 1), requestWrite(1))
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 1), setValue(1)).Times(1);
        EXPECT_CALL(getMockGpio(chassis, 1), requestWrite(0)).Times(0);
        EXPECT_CALL(
            services,
            logError(
                "xyz.openbmc_project.Power.BMC.Reset.ChassisPreviouslyLostPower",
                Entry::Level::Error, testing::_))
            .Times(1);

        chassis.startLatchedFaultCheck();
    }
}

TEST_F(ChassisTests, HandleLatchedFault)
{
    // Test where fault-reset GPIO is not configured — logs PEL, returns true
    {
        MockServices services;
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-latched",
                                GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillOnce(testing::Return(1));
        chassis.monitor();
        ASSERT_EQ(chassis.getFaultLatchedValue(), 1);

        EXPECT_CALL(
            services,
            logError(
                "xyz.openbmc_project.Power.BMC.Reset.ChassisPreviouslyLostPower",
                Entry::Level::Error, testing::_))
            .Times(1);

        chassis.startLatchedFaultCheck();
    }

    // Test where reset GPIO write fails, returns false, retries on next
    // monitor() tick, PEL logged only once across both attempts
    {
        MockServices services;
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-latched",
                                GpioDirection::Input, GpioPolarity::Low));
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-reset",
                                GpioDirection::Output, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true))
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillOnce(testing::Return(true))
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Return(1))
            .WillOnce(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillOnce(testing::Return(1))
            .WillOnce(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 1), foundLine())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 1), requestWrite(1))
            .WillOnce(testing::Return(false))
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 1), setValue(1)).Times(1);
        EXPECT_CALL(getMockGpio(chassis, 1), requestWrite(0)).Times(0);
        EXPECT_CALL(getMockGpio(chassis, 1), release()).Times(0);
        EXPECT_CALL(
            services,
            logError(
                "xyz.openbmc_project.Power.BMC.Reset.ChassisPreviouslyLostPower",
                Entry::Level::Error, testing::_))
            .Times(1);
        chassis.startLatchedFaultCheck();
        chassis.monitor();
        chassis.monitor();
    }

    // Test where reset GPIO write succeeds, returns true, PEL logged
    {
        MockServices services;
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-latched",
                                GpioDirection::Input, GpioPolarity::Low));
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-reset",
                                GpioDirection::Output, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};
        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillOnce(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillOnce(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 1), foundLine())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 1), requestWrite(1))
            .WillOnce(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 1), setValue(1)).Times(1);
        EXPECT_CALL(getMockGpio(chassis, 1), requestWrite(0)).Times(0);
        EXPECT_CALL(getMockGpio(chassis, 1), release()).Times(0);
        EXPECT_CALL(
            services,
            logError(
                "xyz.openbmc_project.Power.BMC.Reset.ChassisPreviouslyLostPower",
                Entry::Level::Error, testing::_))
            .Times(1);

        chassis.startLatchedFaultCheck();
        chassis.monitor();
    }

    // Test where reset GPIO requestWrite fails, reaches threshold, and logs
    // the GPIO write failure PEL once
    {
        MockServices services;
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-latched",
                                GpioDirection::Input, GpioPolarity::Low));
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-reset",
                                GpioDirection::Output, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillRepeatedly(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillRepeatedly(testing::Return(1));

        EXPECT_CALL(getMockGpio(chassis, 1), foundLine())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 1), requestWrite(1))
            .WillRepeatedly(testing::Return(false));
        EXPECT_CALL(getMockGpio(chassis, 1), hasReachedRequestThreshold())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(
            services,
            logError(
                "xyz.openbmc_project.Power.BMC.Reset.ChassisPreviouslyLostPower",
                Entry::Level::Error, testing::_))
            .Times(1);
        EXPECT_CALL(services,
                    logError("xyz.openbmc_project.Power.GPIOWriteFailure",
                             Entry::Level::Error, testing::_))
            .Times(1);

        chassis.startLatchedFaultCheck();
        chassis.monitor();
        chassis.monitor();
    }

    // Test where reset GPIO setValue throws, reaches threshold, and logs the
    // GPIO write failure PEL once
    {
        MockServices services;
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-latched",
                                GpioDirection::Input, GpioPolarity::Low));
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-reset",
                                GpioDirection::Output, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(getMockGpio(chassis, 0), foundLine())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), requestRead())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 0), getValue())
            .WillRepeatedly(testing::Return(1));
        EXPECT_CALL(getMockGpio(chassis, 0), getPreviousValue())
            .WillRepeatedly(testing::Return(1));

        EXPECT_CALL(getMockGpio(chassis, 1), foundLine())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 1), requestWrite(1))
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 1), setValue(1))
            .WillRepeatedly(testing::Throw(std::runtime_error("Write error")));
        EXPECT_CALL(getMockGpio(chassis, 1), hasReachedReadWriteThreshold())
            .WillRepeatedly(testing::Return(true));

        EXPECT_CALL(
            services,
            logError(
                "xyz.openbmc_project.Power.BMC.Reset.ChassisPreviouslyLostPower",
                Entry::Level::Error, testing::_))
            .Times(1);
        EXPECT_CALL(services,
                    logError("xyz.openbmc_project.Power.GPIOWriteFailure",
                             Entry::Level::Error, testing::_))
            .Times(1);

        chassis.startLatchedFaultCheck();
        chassis.monitor();
        chassis.monitor();
    }
}

TEST_F(ChassisTests, GetGpioByName)
{
    // Test where no GPIO name contains the substring — returns nullptr
    {
        MockServices services;
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(services.createGPIO(
            "presence-chassis1", GpioDirection::Input, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};

        EXPECT_EQ(chassis.getGpioByName("fault-reset"), nullptr);
    }

    // Test where GPIO name contains the substring — returns that GPIO
    {
        MockServices services;
        std::vector<std::unique_ptr<Gpio>> gpios{};
        gpios.emplace_back(
            services.createGPIO("power-chs1-sb-fault-reset",
                                GpioDirection::Output, GpioPolarity::Low));

        Chassis chassis{1, services, std::nullopt, std::move(gpios)};

        EXPECT_EQ(chassis.getGpioByName("fault-reset"),
                  chassis.getGpios()[0].get());
    }
}

TEST_F(ChassisTests, initializeChassisGpios)
{
    // Sytem power off :
    {
        MockServices services{};
        Chassis chassis = buildChassis(services);

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        expectPresenceGpioRepeated(chassis, 0, 0);
        expectResetEnableRepeated(chassis, 0);

        expectChassisPowerState(chassis, false); // chassis power off

        // BMC reset
        unExpectSbFaultUnLatched(chassis);
        unExpectSbFaultLatched(chassis);

        chassis.initializeChassisGpios(SystemPowerState::Off);

        // Validate PowerSystemInputs D-Bus interface does not exist:
        //    Confirms it did not get set to Good or Fault.
        EXPECT_EQ(chassis.getPowerSystemInputsInterface(), nullptr);
    }

    // System power on : chassis powered off, chassis present:
    {
        MockServices services{};
        Chassis chassis = buildChassis(services);

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        expectChassisPowerState(chassis, false); // chassis power off
        expectPresenceGpioRepeated(chassis, 1, 0);

        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);

        expectResetEnableRepeated(chassis, 0);
        expectFaultResetRepeated(chassis, 1);

        // BMC reset
        unExpectSbFaultUnLatched(chassis);
        unExpectSbFaultLatched(chassis);

        chassis.initializeChassisGpios(SystemPowerState::On);

        // Validate PowerSystemInputs D-Bus interface does not exist:
        //    Confirms it did not get set to Good or Fault.
        EXPECT_EQ(chassis.getPowerSystemInputsInterface(), nullptr);
    }

    // System power on : chassis powered on, missing chassis !present:
    {
        MockServices services{};
        Chassis chassis = buildChassis(services);

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        expectChassisPowerState(chassis, true); // chassis power on
        expectPresenceGpioRepeated(chassis, 0, 0);

        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 0);

        expectResetEnableRepeated(chassis, 0);
        expectFaultResetRepeated(chassis, 1);

        // BMC reset
        unExpectSbFaultUnLatched(chassis);
        unExpectSbFaultLatched(chassis);

        chassis.initializeChassisGpios(SystemPowerState::On);

        // Validate PowerSystemInputs D-Bus interface does not exist:
        //    Confirms it did not get set to Good or Fault.
        EXPECT_EQ(chassis.getPowerSystemInputsInterface(), nullptr);
    }

    // System power on : chassis powered on : present : fault Unlatched
    {
        MockServices services{};
        Chassis chassis = buildChassis(services);

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        expectChassisPowerState(chassis, true); // chassis power on
        expectPresenceGpioRepeated(chassis, 1, 0);

        // Unlatched
        expectSbFaultUnLatchedRepeated(chassis, 1);

        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);

        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);

        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);
        EXPECT_EQ(chassis.getFaultUnlatchedValue(), 1); // faultUnlatchedValue

        expectResetEnableRepeated(chassis, 0);
        expectFaultResetRepeated(chassis, 1);

        // BMC reset
        unExpectSbFaultUnLatched(chassis);
        unExpectSbFaultLatched(chassis);

        chassis.initializeChassisGpios(SystemPowerState::On); // system power on

        // Validate PowerSystemInputs D-Bus interface set:
        EXPECT_EQ(chassis.getPowerSystemInputsInterface()->status(),
                  PowerSystemInputs::Status::Fault);
    }
}

TEST_F(ChassisTests, initializeChassisGpiosTimerCallback)
{
    // Test Present sled, no faults, isChassisPoweredOn() returns
    //     nullopt(status monitor throws), first attempt — 60-second timer
    //     is started:
    {
        MockServices services{};
        Chassis chassis = buildChassis(services);

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        auto monitorOwner =
            std::make_unique<testing::NiceMock<MockChassisStatusMonitor>>();
        auto* mockMonitor = monitorOwner.get();
        chassis.setChassisStatusMonitor(std::move(monitorOwner));
        EXPECT_CALL(*mockMonitor, isPoweredOn())
            // initializeChassisGpios() would expect Throw exception error
            .WillOnce(
                testing::Throw(std::runtime_error("D-Bus not yet available")))
            // initializeChassisGpiosTimerCallback() would expect Power on
            .WillOnce(testing::Return(true));

        expectPresenceGpioRepeated(chassis, 1);
        expectPresenceGpioRepeated(chassis, 1, 0);

        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);

        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);

        //  BMC reset
        chassis.initializeChassisGpios(
            SystemPowerState::On); // expect throw exception

        // Could not read power state is set to Missing while waiting for
        // timer

        // Validate PowerSystemInputs D-Bus interface does not exist:
        EXPECT_EQ(chassis.getPowerSystemInputsInterface(), nullptr);

        // Running call back handler due to no power status above.
        expectSbFaultUnLatched(chassis, 0);
        expectSbFaultLatched(chassis, 0);

        expectResetEnable(chassis, 1);
        expectFaultReset(chassis, 0);

        chassis.initializeChassisGpiosTimerCallback();

        // Validate PowerSystemInputs D-Bus interface set:
        EXPECT_EQ(chassis.getPowerSystemInputsInterface()->status(),
                  PowerSystemInputs::Status::Good);

        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);
        EXPECT_EQ(chassis.getFaultUnlatchedValue(), 0);
        EXPECT_EQ(chassis.getFaultLatchedValue(), 0);

        // Validate PowerSystemInputs D-Bus interface set:
        EXPECT_EQ(chassis.getPowerSystemInputsInterface()->status(),
                  PowerSystemInputs::Status::Good);
    }
}

TEST_F(ChassisTests, handlePowerStateChange)
{
    // Present - Power On, unLatched(disabled)
    {
        MockServices services{};
        Chassis chassis = buildChassis(services);

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        // Setup expectations for 3 monitor() calls
        // Present
        expectPresenceGpioRepeated(chassis, 1, 0);
        chassis.initializePresence();

        // Unlatched
        EXPECT_CALL(getMockGpio(chassis, 1), foundLine())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 1), requestRead())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 1), getValue())
            .WillOnce(testing::Return(0))  // First call
            .WillOnce(testing::Return(0)); // Second call
        EXPECT_CALL(getMockGpio(chassis, 1), getPreviousValue())
            .WillOnce(testing::Return(0))  // First call
            .WillOnce(testing::Return(0)); // Second call
        EXPECT_CALL(getMockGpio(chassis, 1), release()).Times(0);

        // Monitor does check on Latched
        EXPECT_CALL(getMockGpio(chassis, 2), foundLine())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 2), requestRead())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 2), getValue())
            .WillRepeatedly(testing::Return(0));
        EXPECT_CALL(getMockGpio(chassis, 2), getPreviousValue())
            .WillRepeatedly(testing::Return(0));
        EXPECT_CALL(getMockGpio(chassis, 2), release()).Times(0);

        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);
        EXPECT_EQ(chassis.getFaultUnlatchedValue(), 0);
        EXPECT_EQ(chassis.getFaultLatchedValue(), 0);

        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);
        EXPECT_EQ(chassis.getFaultUnlatchedValue(), 0);
        EXPECT_EQ(chassis.getFaultLatchedValue(), 0);

        expectResetEnable(chassis, 1);
        expectFaultReset(chassis, 0);
        // handlePowerStateChange does not check Latched.
        unExpectSbFaultLatched(chassis);

        chassis.handlePowerStateChange(true);

        // Validate PowerSystemInputs D-Bus interface set:
        EXPECT_EQ(chassis.getPowerSystemInputsInterface()->status(),
                  PowerSystemInputs::Status::Good);
    }

    // Present - Power On, unLatched(enabled)
    {
        MockServices services{};
        Chassis chassis = buildChassis(services);

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        // Setup expectations for 3 monitor() calls
        // Present
        expectPresenceGpioRepeated(chassis, 1, 0);
        chassis.initializePresence();

        // Unlatched
        EXPECT_CALL(getMockGpio(chassis, 1), foundLine())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 1), requestRead())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 1), getValue())
            .WillOnce(testing::Return(0))  // First call
            .WillOnce(testing::Return(1))  // Second call
            .WillOnce(testing::Return(1)); // Third call
        EXPECT_CALL(getMockGpio(chassis, 1), getPreviousValue())
            .WillOnce(testing::Return(0))  // First call
            .WillOnce(testing::Return(0))  // Second call
            .WillOnce(testing::Return(1)); // Third call
        EXPECT_CALL(getMockGpio(chassis, 1), release()).Times(0);

        // Monitor does check on Latched
        EXPECT_CALL(getMockGpio(chassis, 2), foundLine())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 2), requestRead())
            .WillRepeatedly(testing::Return(true));
        EXPECT_CALL(getMockGpio(chassis, 2), getValue())
            .WillRepeatedly(testing::Return(0));
        EXPECT_CALL(getMockGpio(chassis, 2), getPreviousValue())
            .WillRepeatedly(testing::Return(0));
        EXPECT_CALL(getMockGpio(chassis, 2), release()).Times(0);

        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);
        EXPECT_EQ(chassis.getFaultUnlatchedValue(), 0);
        EXPECT_EQ(chassis.getFaultLatchedValue(), 0);

        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);
        EXPECT_EQ(chassis.getFaultUnlatchedValue(), 0);
        EXPECT_EQ(chassis.getFaultLatchedValue(), 0);

        chassis.monitor();
        EXPECT_EQ(chassis.getPresenceGPIOValue(), 1);
        EXPECT_EQ(chassis.getFaultUnlatchedValue(), 1);
        EXPECT_EQ(chassis.getFaultLatchedValue(), 0);

        expectResetEnable(chassis, 0);
        expectFaultReset(chassis, 1);
        unExpectSbFaultLatched(chassis);

        chassis.handlePowerStateChange(true);

        // Validate PowerSystemInputs D-Bus interface set:
        EXPECT_EQ(chassis.getPowerSystemInputsInterface()->status(),
                  PowerSystemInputs::Status::Fault);
    }

    // Present - Power Off: reset latching disabled, fault-reset held high
    {
        MockServices services{};
        Chassis chassis = buildChassis(services);

        expectPresenceGpioRepeated(chassis, 1, 0);
        chassis.initializePresence();

        expectResetEnable(chassis, 0);
        expectFaultReset(chassis, 1);
        EXPECT_CALL(services, logError).Times(0);

        chassis.handlePowerStateChange(false);
    }
}

TEST_F(ChassisTests, handleSystemPoweredOff)
{
    // System available: GPIOs are written on power off.
    {
        MockServices services{};
        Chassis chassis = buildChassis(services);

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(true));

        // Present
        expectPresenceGpioRepeated(chassis, 1, 0);
        chassis.initializePresence();

        expectResetEnable(chassis, 0);
        expectFaultReset(chassis, 1);

        chassis.handleSystemPoweredOff();
    }

    // System not available: GPIO writes are skipped on power off.
    {
        MockServices services{};
        Chassis chassis = buildChassis(services);

        EXPECT_CALL(*createMockChassisStatusMonitor(services, chassis),
                    isAvailable())
            .WillRepeatedly(testing::Return(false));

        unExpectResetEnable(chassis);
        unExpectFaultReset(chassis);

        chassis.handleSystemPoweredOff();
    }
}
