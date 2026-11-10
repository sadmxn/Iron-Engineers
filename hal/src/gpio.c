// gpio.c - libgpiod 2.x wrapper (see gpio.h)
#include "hal/gpio.h"

#include <dirent.h>
#include <gpiod.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CONSUMER "bench_analyzer"

struct GpioLine {
    struct gpiod_chip *chip;
    struct gpiod_line_request *request;
    unsigned int offset;
};

// Search every /dev/gpiochipN for a line with this name.
static struct gpiod_chip *findLine(const char *name, unsigned int *offsetOut)
{
    DIR *dir = opendir("/dev");
    if (!dir) {
        perror("opendir /dev");
        return NULL;
    }

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strncmp(entry->d_name, "gpiochip", 8) != 0) {
            continue;
        }
                char path[sizeof("/dev/") + sizeof(entry->d_name)];
        snprintf(path, sizeof(path), "/dev/%s", entry->d_name);

        struct gpiod_chip *chip = gpiod_chip_open(path);
        if (!chip) {
            continue;
        }
        int offset = gpiod_chip_get_line_offset_from_name(chip, name);
        if (offset >= 0) {
            *offsetOut = (unsigned int)offset;
            closedir(dir);
            return chip;
        }
        gpiod_chip_close(chip);
    }
    closedir(dir);
    fprintf(stderr, "GPIO: line '%s' not found on any gpiochip\n", name);
    return NULL;
}

static GpioLine *requestLine(const char *name,
                             enum gpiod_line_direction direction,
                             enum gpiod_line_bias bias,
                             bool initialHigh)
{
    unsigned int offset = 0;
    struct gpiod_chip *chip = findLine(name, &offset);
    if (!chip) {
        return NULL;
    }

    struct gpiod_line_settings *settings = gpiod_line_settings_new();
    struct gpiod_line_config *lineCfg = gpiod_line_config_new();
    struct gpiod_request_config *reqCfg = gpiod_request_config_new();
    struct gpiod_line_request *request = NULL;

    if (settings && lineCfg && reqCfg) {
        gpiod_line_settings_set_direction(settings, direction);
        gpiod_line_settings_set_bias(settings, bias);
        if (direction == GPIOD_LINE_DIRECTION_OUTPUT) {
            gpiod_line_settings_set_output_value(settings,
                initialHigh ? GPIOD_LINE_VALUE_ACTIVE : GPIOD_LINE_VALUE_INACTIVE);
        }
        if (gpiod_line_config_add_line_settings(lineCfg, &offset, 1, settings) == 0) {
            gpiod_request_config_set_consumer(reqCfg, CONSUMER);
            request = gpiod_chip_request_lines(chip, reqCfg, lineCfg);
        }
    }

    gpiod_request_config_free(reqCfg);
    gpiod_line_config_free(lineCfg);
    gpiod_line_settings_free(settings);

    if (!request) {
        perror("GPIO: request failed (run with sudo? line busy?)");
        gpiod_chip_close(chip);
        return NULL;
    }

    GpioLine *line = malloc(sizeof(*line));
    if (!line) {
        gpiod_line_request_release(request);
        gpiod_chip_close(chip);
        return NULL;
    }
    line->chip = chip;
    line->request = request;
    line->offset = offset;
    return line;
}

GpioLine *Gpio_openOutput(const char *name, bool initialHigh)
{
    return requestLine(name, GPIOD_LINE_DIRECTION_OUTPUT,
                       GPIOD_LINE_BIAS_AS_IS, initialHigh);
}

GpioLine *Gpio_openInput(const char *name, bool pullUp)
{
    return requestLine(name, GPIOD_LINE_DIRECTION_INPUT,
                       pullUp ? GPIOD_LINE_BIAS_PULL_UP : GPIOD_LINE_BIAS_AS_IS,
                       false);
}

int Gpio_read(GpioLine *line)
{
    if (!line) {
        return -1;
    }
    enum gpiod_line_value value = gpiod_line_request_get_value(line->request, line->offset);
    if (value == GPIOD_LINE_VALUE_ERROR) {
        return -1;
    }
    return value == GPIOD_LINE_VALUE_ACTIVE ? 1 : 0;
}

void Gpio_write(GpioLine *line, bool high)
{
    if (!line) {
        return;
    }
    gpiod_line_request_set_value(line->request, line->offset,
        high ? GPIOD_LINE_VALUE_ACTIVE : GPIOD_LINE_VALUE_INACTIVE);
}

void Gpio_close(GpioLine *line)
{
    if (!line) {
        return;
    }
    gpiod_line_request_release(line->request);
    gpiod_chip_close(line->chip);
    free(line);
}
