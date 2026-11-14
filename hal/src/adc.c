// adc.c
// Reads the MCP3208 analog-to-digital converter over SPI.
// (SPI setup and channel-read code adapted from my Assignment 1 joystick module.)

#include "hal/adc.h"
#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <linux/spi/spidev.h>

#define SPI_DEVICE                 "/dev/spidev0.0"
#define SPI_SPEED_HZ               250000
#define SPI_BITS_PER_WORD          8
#define SPI_TRANSFER_LENGTH        3
#define MCP3208_START_SINGLE_ENDED 0x06   // start bit + single-ended mode
#define MCP3208_RESULT_HIGH_MASK   0x0F   // low 4 bits of byte 1 hold the top of the result

static int spiFd = -1;

void Adc_init(void)
{
    assert(spiFd < 0);

    spiFd = open(SPI_DEVICE, O_RDWR);
    if (spiFd < 0) {
        perror("Cannot open SPI device");
        exit(EXIT_FAILURE);
    }

    uint8_t mode = SPI_MODE_0;
    uint8_t bits = SPI_BITS_PER_WORD;
    uint32_t speed = SPI_SPEED_HZ;

    if (ioctl(spiFd, SPI_IOC_WR_MODE, &mode) < 0 ||
        ioctl(spiFd, SPI_IOC_WR_BITS_PER_WORD, &bits) < 0 ||
        ioctl(spiFd, SPI_IOC_WR_MAX_SPEED_HZ, &speed) < 0) {
        perror("SPI configuration failed");
        close(spiFd);
        spiFd = -1;
        exit(EXIT_FAILURE);
    }
}

int Adc_readChannel(int channel)
{
    assert(spiFd >= 0);
    assert(channel >= 0 && channel < ADC_NUM_CHANNELS);

    uint8_t tx[SPI_TRANSFER_LENGTH] = {
        (uint8_t)(MCP3208_START_SINGLE_ENDED | ((channel & 0x04) >> 2)),
        (uint8_t)((channel & 0x03) << 6),
        0x00
    };
    uint8_t rx[SPI_TRANSFER_LENGTH] = {0};

    struct spi_ioc_transfer transfer = {
        .tx_buf = (unsigned long)tx,
        .rx_buf = (unsigned long)rx,
        .len = SPI_TRANSFER_LENGTH,
        .speed_hz = SPI_SPEED_HZ,
        .bits_per_word = SPI_BITS_PER_WORD
    };

    if (ioctl(spiFd, SPI_IOC_MESSAGE(1), &transfer) < 1) {
        perror("SPI read failed");
        exit(EXIT_FAILURE);
    }

    return ((rx[1] & MCP3208_RESULT_HIGH_MASK) << 8) | rx[2];
}

void Adc_cleanup(void)
{
    if (spiFd >= 0) {
        close(spiFd);
        spiFd = -1;
    }
}