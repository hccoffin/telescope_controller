#include <stdint.h>
#include "hardware/pio.h"
#include "hardware/dma.h"
#include "hardware/clocks.h"


const uint8_t log2_n_samples = 5;
const uint8_t log2_n_bytes = log2_n_samples + 2;  // 4 bytes per u32 word
const uint32_t n_samples = 1 << log2_n_samples;
const uint32_t n_bytes = 1 << log2_n_bytes;

struct Encoder {
  uint8_t pin1;
  
  // PIO
  PIO pio;
  uint32_t sm;

  // DMA
  int dma_ch_a;  
  int dma_ch_b;
  uint32_t __attribute__((aligned(n_bytes))) data[n_samples];
}

PIO pio = pio0;
const uint8_t en12_pin1 = 5;  // (encoder is on pins 5 and 6)
uint32_t en12_sm = 0;

int en12_chan_a;
int en12_chan_b;


uint32_t __attribute__((aligned(n_bytes))) en12_buffer[n_samples];

const uint32_t dma_transfer_size = 512 * n_bytes;  // TODO: probably make this value close to 0xFFFF_FFFF

const uint8_t in1 = 0;
const uint8_t in2 = 1;
// const uint8_t r_en = 2;
// const uint8_t rpwm = 3;

static const uint16_t pico_encoder_program_instructions[] = {
  0x4040,  // 0
  0x4020,  // 1
  0x0043,  // 2
  0x60c2,  // 3
  0x4002,  // 4
  0xa0ee,  // 5
  0xa0a7,  // 6
  0x0088,  // 7
  0x0000,  // 8
  0xa04a,  // 9
  0x008b,  // 10
  0xa04a,  // 11
  0x0000,  // 12
  0x0000,  // 13
  0x0000,  // 14
  0x0002,  // 15
  0x0502,  // 16
  0x0009,  // 17
  0x0107,  // 18
  0x0502,  // 19
  0x0107,  // 20
  0x0502,  // 21
  0x0502,  // 22
  0x0009,  // 23
  0x0009,  // 24
  0x0502,  // 25
  0x0502,  // 26
  0x0107,  // 27
  0x0502,  // 28
  0x0107,  // 29
  0x0009,  // 30
  0x0502,  // 31
};
static const struct pio_program pico_encoder_program = {
  .instructions = pico_encoder_program_instructions,
  .length = 32,
  .origin = 0,
  .pio_version = 0,
};
const uint32_t wrap_target = 0;
const uint32_t wrap = 12;

// uint32_t clock_MHz;
static inline void pico_encoder_program_init(PIO pio, uint32_t sm, uint32_t pin_A) {
  // clock_MHz = clock_get_hz(clk_sys) / 1000000;

  pio_gpio_init(pio, pin_A);
  pio_gpio_init(pio, pin_A + 1);

  pio_sm_set_consecutive_pindirs(pio, sm, pin_A, 2, false);

  pio_sm_config c = pio_get_default_sm_config();
  sm_config_set_wrap(&c, wrap_target, wrap);
  sm_config_set_in_pins(&c, pin_A);
  // shift to left, auto-push at 32 bits
  sm_config_set_in_shift(&c, false, true, 32);
  sm_config_set_out_shift(&c, true, false, 32);
  // don't join FIFO's
  sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_NONE);

  // always run at sysclk, to have the maximum possible time resolution
  sm_config_set_clkdiv_int_frac8(&c, 1, 0);

  pio_sm_init(pio, sm, 3, &c);

  // set up status to be rx_fifo < 1
  // pio->sm[sm].execctrl = ((pio->sm[sm].execctrl & 0xFFFFFF80) | 0x12);

  // init the state machine according to the current phase. Since we are
  // setting the state running PIO instructions from C state, the encoder may
  // step during this initialization. This should not be a problem though,
  // because as long as it is just one step, the state machine will update
  // correctly when it starts. We disable interrupts anyway, to be safe
  uint32_t ints = save_and_disable_interrupts();

  uint32_t pin_state = (gpio_get_all() >> pin_A) & 3;

  // to setup the state machine, we need to set the lower 2 bits of OSR to be
  // the negated pin state
  pio_sm_exec(pio, sm, pio_encode_set(pio_y, ~pin_state));
  pio_sm_exec(pio, sm, pio_encode_mov(pio_osr, pio_y));

  // also set the Y (current step) so that the lower 2 bits of Y have a 1:1
  // mapping to the current phase (input pin state). That simplifies the code
  // to compensate for differences in encoder phase sizes:
  uint32_t position;
  switch (pin_state) {
    case 0: position = 0; break;
    case 1: position = 3; break;
    case 2: position = 1; break;
    case 3: position = 2; break;
  }
  pio_sm_exec(pio, sm, pio_encode_set(pio_y, position));

  pio_sm_set_enabled(pio, sm, true);

  restore_interrupts(ints);
}


// const uint32_t planetary_ratio = 36;
// const uint32_t worm_ratio = 144;
// const uint32_t encoder_ticks_per_rev = 400;
// uint32_t steps_per_arcmin = (planetary_ratio * worm_ratio * encoder_ticks_per_rev) / (360 * 60);  // this divides perfectly so no need to convert to floats

const uint32_t max_pwm = 2048;  //2^11

void setup() {
  en12_chan_a = dma_claim_unused_channel(true);
  en12_chan_b = dma_claim_unused_channel(true);

  dma_channel_config cfg_a = dma_channel_get_default_config(en12_chan_a);
  channel_config_set_transfer_data_size(&cfg_a, DMA_SIZE_32);
  channel_config_set_read_increment(&cfg_a, false);
  channel_config_set_write_increment(&cfg_a, true);
  chaen12_buffer_config_set_dreq(&cfg_a, pio_get_dreq(pio0, en12_sm, false));
  channel_config_set_ring(&cfg_a, true, log2_n_bytes);
  channel_config_set_chain_to(&cfg_a, en12_chan_b);


  dma_channel_configure(
    chan_a,
    &cfg_a,
    &dest[0],          // Write address
    &pio0->rxf[sm12],  // Read address
    dma_transfer_size, // Number of transfers
    false              // Don't start yet
  );

  dma_channel_config cfg_b = dma_channel_get_default_config(en12_chan_b);
  channel_config_set_transfer_data_size(&cfg_b, DMA_SIZE_32);
  channel_config_set_read_increment(&cfg_b, false);
  chaen12_buffer_config_set_write_increment(&cfg_b, true);
  channel_config_set_dreq(&cfg_b, pio_get_dreq(pio0, en12_sm, false));
  channel_config_set_ring(&cfg_b, true, log2_n_bytes);
  channel_config_set_chain_to(&cfg_b, en12_chan_a);

  dma_channel_configure(
    chan_b,
    &cfg_b,
    &dest[0],          // Write address
    &pio0->rxf[sm12],  // Read address
    dma_transfer_size, // Number of transfers
    false              // Don't start yet
  );

  dma_channel_start(en12_chan_a);

  delay(100);

  pio_sm_claim(pio, en12_sm);
  pio_add_program(pio, &pico_encoder_program);
  pico_encoder_program_init(pio, en12_sm, en12_pin1);

  Serial.begin(115200);
  while (!Serial) {
    delay(1);
  }
  analogWriteFreq(32000);
  analogWriteResolution(11);  // resolution drops by 1 bit (starting at 16) every time you double above 1 kHz according to https://arduino-pico.readthedocs.io/en/latest/analog.html
  pinMode(in1, OUTPUT);
  pinMode(in2, OUTPUT);
  // pinMode(lpwm, OUTPUT);
  // pinMode(rpwm, OUTPUT);
}

float delta_int = 0.0;
float p = 5000000.0;en12_buffer
float i = 1000.0;
en12_buffer
void loop() {en12_buffer
  uint32_t a_count = dma_hw-en12_bufferchan_a].transfer_count;
  uint32_t b_count = dma_hw->ch[en12_chan_b].transfer_count;
  uint32_t idx_next_enc_count = (dma_transfer_size - max(a_count, b_count));
  idx_next_enc_count = (idx_next_enc_count - (idx_next_enc_count % 2)) % n_samples;
  uint32_t ticks = -dest[(idx_next_enc_count - 1) % n_samples];
  uint32_t enc_count = dest[(idx_next_enc_count - 2) % n_samples];
  uint32_t last_ticks = -dest[(idx_next_enc_count - 3) % n_samples];
  uint32_t last_enc_count = dest[(idx_next_enc_count - 4) % n_samples];
  uint32_t dticks = ticks - last_ticks;

  float speed = 0.0;
  if (dticks > 0) {
    speed = 1.0 / (float) dticks;
  }
  float target = 0.0003;

  float delta = target - speed;
  delta_int += delta;
  delta_int = constrain(delta_int, -100.0 / i, 100.0 / i);

  float p_term = p * delta;
  float i_term = i * delta_int;
  float control = 750 + p_term + i_term;
  control = constrain(control, 500, 900);

  analogWrite(in1, max_pwm - (int) control);
  analogWrite(in2, max_pwm);

  Serial.print(speed, 10);
  Serial.print("   ");
  Serial.print(p_term, 10);
  Serial.print("   ");
  Serial.print(i_term, 10);
  Serial.print("   ");
  Serial.print(control, 10);
  Serial.println("");

  // Serial.print(ticks);
  // Serial.print("   ");
  // Serial.print(enc_count);
  // Serial.print("   ");
  // Serial.print(last_ticks);
  // Serial.print("   ");
  // Serial.print(last_enc_count);
  // Serial.print("   ");
  // Serial.print(dticks);
  // Serial.print("   ");

  // Serial.print(a_count, HEX);
  // Serial.print("   ");
  // Serial.print(b_count, HEX);
  // Serial.print("   ");
  // Serial.print(idx_next_enc_count);
  // Serial.print("   ");
  // uint32_t max_i = 1;
  // uint32_t max_clk = -dest[1];
  // for (uint32_t i = 0; i < n_samples; i++) {
  //   if (i % 2 == 1) {
  //     uint32_t clk = -dest[i];
  //     if (clk > max_clk) {
  //       max_clk = clk;
  //       max_i = i;
  //     }
  //     Serial.print(clk);
  //   } else {
  //     Serial.print(dest[i]);
  //   }
  //   Serial.print(" ");
  // }
  // Serial.println("");

  // Serial.print(max_i);
  // Serial.print("   ");
  // Serial.print(max_clk);
  // Serial.println("");

  // encoder.update();
  // if (encoder.speed != 0) {
  //   speed = encoder.speed;
  // }
  // // Serial.print(encoder.position);
  // // Serial.print(" ");
  // // Serial.print(encoder.speed);
  // // Serial.print(" ");
  // // Serial.print(encoder.step);
  // // Serial.println("");
  // if (encoder.step > planetary_ratio * encoder_ticks_per_rev * i / 4) { // one rotation of planetary output
  //   // analogWrite(rpwm, 0);
  //   Serial.print(encoder.position);
  //   Serial.print(" ");
  //   Serial.print(speed);
  //   Serial.print(" ");
  //   Serial.print(encoder.step);
  //   Serial.print(" ");
  //   Serial.print((60 * encoder.step) / steps_per_arcmin);
  //   Serial.println("");
  //   // delay(1000);
  //   i += 1;
  // }
  delay(1);
}
