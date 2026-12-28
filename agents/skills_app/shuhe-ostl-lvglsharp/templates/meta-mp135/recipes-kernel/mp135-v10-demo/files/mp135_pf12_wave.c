// SPDX-License-Identifier: GPL-2.0
/* PF12/ADC1 INP6 finite continuous capture. No cyclic DMA, mmap or ring.
 * ST MP13 register definitions: linux a6d3e9cd96b6 stm32-adc-core.h.
 * Sysfs capture triggers one bounded transfer; data is immutable until the
 * next capture. Launcher enforces a single consumer across both files.
 * Removal removes sysfs entries (waits for readers) before releasing DMA.
 */
#include <linux/clk.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/dmaengine.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>

#define ISR 0x00
#define IER 0x04
#define CR 0x08
#define CFGR 0x0c
#define CFGR2 0x10
#define SMPR1 0x14
#define SMPR2 0x18
#define SQR1 0x30
#define SQR2 0x34
#define SQR3 0x38
#define SQR4 0x3c
#define DR 0x40
#define DIFSEL 0xb0
#define CCR 0x308
#define ADEN BIT(0)
#define ADDIS BIT(1)
#define ADSTART BIT(2)
#define ADSTP BIT(4)
#define ADVREGEN BIT(28)
#define DEEPPWD BIT(29)
#define ADCALDIF BIT(30)
#define ADCAL BIT(31)
#define EOC BIT(2)
#define EOS BIT(3)
#define ADRDY BIT(0)
#define OVR BIT(4)
#define TIMEOUT 100000
#define DISCARD 2

static unsigned int samples=20000;
module_param(samples,uint,0444);
MODULE_PARM_DESC(samples,"Samples per finite capture, 100..30000; first 2 discarded");
static unsigned int smp=0;
module_param(smp,uint,0444);
MODULE_PARM_DESC(smp,"SMPR1 SMP code 0..7: 2.5,6.5,12.5,24.5,47.5,92.5,247.5,640.5 cycles");
static const unsigned int smp_total[8]={15,19,25,37,60,105,260,653};

struct wave_adc {
 void __iomem *base;
 struct clk *bus,*adc;
 struct dma_chan *dma;
 dma_addr_t dma_addr;
 u16 *buffer;
 struct mutex lock;
 struct completion done;
 struct bin_attribute data_attr;
 unsigned long adc_clock;
 u64 start_ns,done_ns;
 u32 overrun;
 u32 channel;
 u32 diff_mask;
 bool valid;
};

static int power_off(struct wave_adc *a)
{
 u32 v;
 int ret=0;
 if (readl(a->base+CR)&ADSTART) {
  writel(readl(a->base+CR)|ADSTP,a->base+CR);
  ret=readl_poll_timeout(a->base+CR,v,!(v&ADSTART),5,TIMEOUT);
 }
 if (!ret && (readl(a->base+CR)&ADEN)) {
  writel(readl(a->base+CR)|ADDIS,a->base+CR);
  ret=readl_poll_timeout(a->base+CR,v,!(v&ADEN),5,TIMEOUT);
 }
 if (!ret) writel(DEEPPWD,a->base+CR);
 return ret;
}

static void dma_done(void *argument)
{
 struct wave_adc *a=argument;
 /* Only request stop here; no wait, allocation, memory copy or free in IRQ. */
 writel(readl(a->base+CR)|ADSTP,a->base+CR);
 a->done_ns=ktime_get_ns();
 complete(&a->done);
}

static ssize_t capture_show(struct device *dev,struct device_attribute *attr,char *buf)
{
 struct wave_adc *a=dev_get_drvdata(dev);
 struct dma_slave_config cfg={0};
 struct dma_async_tx_descriptor *descriptor;
 dma_cookie_t cookie;
 u32 v,saved_ccr=0;
 int ret,off_ret;
 long waited;
 bool touched=false,submitted=false;
 unsigned long source;
 (void)attr;
 if (mutex_lock_interruptible(&a->lock)) return -ERESTARTSYS;
 a->valid=false;
 ret=clk_prepare_enable(a->bus);
 if (ret) goto unlock;
 ret=clk_prepare_enable(a->adc);
 if (ret) goto bus_off;
 source=clk_get_rate(a->adc);
 if (!source || source>140000000UL) { ret=-ERANGE; goto clocks_off; }
 v=readl(a->base+CR);
 if (v==~0U) { ret=-EIO; goto clocks_off; }
 ret=readl_poll_timeout(a->base+CR,v,!(v&ADCAL),5,TIMEOUT);
 if (ret) goto clocks_off;
 writel(0,a->base+IER);
 ret=power_off(a);
 if (ret) goto clocks_off;
 saved_ccr=readl(a->base+CCR);
 /* 5MS attempt: ADC source /1 = 75MHz, short sample for max rate. */
 writel(saved_ccr&~(GENMASK(21,18)|GENMASK(17,16)),a->base+CCR);
 touched=true;
 a->adc_clock=source;
 writel(ADVREGEN,a->base+CR);
 usleep_range(20,40);
 writel(a->diff_mask,a->base+DIFSEL);
 writel(0,a->base+CFGR); writel(0,a->base+CFGR2);
 /* SMP from module param; conversion=12.5 cycles. */
 writel((smp&7U)<<18,a->base+SMPR1); writel(0,a->base+SMPR2);
 writel((a->channel&0x1fU)<<6,a->base+SQR1);
 writel(0,a->base+SQR2); writel(0,a->base+SQR3); writel(0,a->base+SQR4);
 writel(ADVREGEN,a->base+CR);
 writel(ADVREGEN|ADCAL,a->base+CR);
 ret=readl_poll_timeout(a->base+CR,v,!(v&ADCAL),5,TIMEOUT);
 if (ret) goto adc_off;
 if (a->diff_mask) {
  writel(ADVREGEN|ADCALDIF|ADCAL,a->base+CR);
  ret=readl_poll_timeout(a->base+CR,v,!(v&ADCAL),5,TIMEOUT);
  writel(ADVREGEN,a->base+CR);
  if (ret) goto adc_off;
 }
 writel(ADRDY|EOC|EOS|OVR,a->base+ISR);
 writel(ADVREGEN|ADEN,a->base+CR);
 ret=readl_poll_timeout(a->base+ISR,v,v&ADRDY,5,TIMEOUT);
 if (ret) goto adc_off;
 cfg.direction=DMA_DEV_TO_MEM;
 cfg.src_addr=0x48003000+DR;
 cfg.src_addr_width=DMA_SLAVE_BUSWIDTH_2_BYTES;
 cfg.src_maxburst=1;
 ret=dmaengine_slave_config(a->dma,&cfg);
 if (ret) goto adc_off;
 reinit_completion(&a->done);
 descriptor=dmaengine_prep_slave_single(a->dma,a->dma_addr,(samples+DISCARD)*2,
                  DMA_DEV_TO_MEM,DMA_PREP_INTERRUPT|DMA_CTRL_ACK);
 if (!descriptor) { ret=-EIO; goto adc_off; }
 descriptor->callback=dma_done; descriptor->callback_param=a;
 cookie=dmaengine_submit(descriptor);
 ret=dma_submit_error(cookie);
 if (ret) goto adc_off;
 submitted=true;
 /* 12-bit, continuous, overwrite on overrun, continuing DMA requests. */
 writel(BIT(13)|BIT(12)|BIT(1)|BIT(0),a->base+CFGR);
 writel(EOC|EOS|OVR,a->base+ISR);
 dma_async_issue_pending(a->dma);
 a->start_ns=ktime_get_ns();
 writel(readl(a->base+CR)|ADSTART,a->base+CR);
 waited=wait_for_completion_interruptible_timeout(&a->done,msecs_to_jiffies(3000));
 if (waited<=0) { ret=waited?waited:-ETIMEDOUT; goto adc_off; }
 if (dmaengine_tx_status(a->dma,cookie,NULL)!=DMA_COMPLETE) { ret=-EIO; goto adc_off; }
 ret=readl_poll_timeout(a->base+CR,v,!(v&ADSTART),5,TIMEOUT);
 if (ret) goto adc_off;
 a->overrun=!!(readl(a->base+ISR)&OVR);
 ret=0;
adc_off:
 /* Always stop ADC requests and synchronize DMA before buffer can be reused. */
 off_ret=power_off(a);
 if (submitted) dmaengine_terminate_sync(a->dma);
 if (!ret) ret=off_ret;
 if (touched && !off_ret) writel(saved_ccr,a->base+CCR);
clocks_off:
 clk_disable_unprepare(a->adc);
bus_off:
 clk_disable_unprepare(a->bus);
unlock:
 if (!ret) a->valid=true;
 mutex_unlock(&a->lock);
 if (ret) return ret;
 return sysfs_emit(buf,"%u %lu %u %llu %u\n",samples,a->adc_clock,smp_total[smp&7U],
                   a->done_ns-a->start_ns,a->overrun);
}
static DEVICE_ATTR(capture,0400,capture_show,NULL);

static ssize_t data_read(struct file *file,struct kobject *kobj,
                        struct bin_attribute *attr,char *buf,loff_t offset,size_t count)
{
 struct wave_adc *a=dev_get_drvdata(kobj_to_dev(kobj));
 ssize_t result;
 (void)file; (void)attr;
 if (offset<0) return -EINVAL;
 if (mutex_lock_interruptible(&a->lock)) return -ERESTARTSYS;
 if (!a->valid) { result=-ENODATA; goto out; }
 if (offset>=(loff_t)samples*2) { result=0; goto out; }
 count=min_t(size_t,count,samples*2-offset);
 memcpy(buf,(u8 *)(a->buffer+DISCARD)+offset,count);
 result=count;
out:
 mutex_unlock(&a->lock);
 return result;
}

static int wave_probe(struct platform_device *pdev)
{
 struct wave_adc *a;
 struct resource *r;
 int ret;
 if (samples<100 || samples>30000) return -EINVAL;
 r=platform_get_resource(pdev,IORESOURCE_MEM,0);
 if (!r || r->start!=0x48003000 || resource_size(r)<0x30c) return -ENODEV;
 a=devm_kzalloc(&pdev->dev,sizeof(*a),GFP_KERNEL);
 if (!a) return -ENOMEM;
 { struct device_node *np=pdev->dev.of_node; u32 v;
   a->channel=6; a->diff_mask=0;
   if (np) {
    /* The scope/wave capture can use a dedicated channel (e.g. PF12/ADC1_INP6)
     * while the streaming/SDR driver uses another ADC1 channel (e.g. PB1/ADC5).
     * Fall back to the legacy shuhe,channels + shuhe,diff-mask behavior. */
    if (of_property_read_u32(np,"shuhe,scope-channel",&v)==0 && v<=18) {
      a->channel=v;
      if (of_property_read_u32(np,"shuhe,scope-diff-mask",&v)==0)
        a->diff_mask=v&GENMASK(18,0);
    } else {
      if (of_property_read_u32(np,"shuhe,diff-mask",&v)==0)
        a->diff_mask=v&GENMASK(18,0);
      if (of_property_read_u32(np,"shuhe,channels",&v)==0 && v<=18)
        a->channel=v;
    }
   }
   if (a->channel>18) return -EINVAL;
 }
 a->base=devm_ioremap_resource(&pdev->dev,r);
 if (IS_ERR(a->base)) return PTR_ERR(a->base);
 a->bus=devm_clk_get(&pdev->dev,"bus");
 if (IS_ERR(a->bus)) return PTR_ERR(a->bus);
 a->adc=devm_clk_get(&pdev->dev,"adc");
 if (IS_ERR(a->adc)) return PTR_ERR(a->adc);
 a->dma=dma_request_chan(&pdev->dev,"rx");
 if (IS_ERR(a->dma)) return PTR_ERR(a->dma);
 a->buffer=dmam_alloc_coherent(&pdev->dev,(samples+DISCARD)*2,&a->dma_addr,GFP_KERNEL);
 if (!a->buffer) { ret=-ENOMEM; goto dma_release; }
 mutex_init(&a->lock); init_completion(&a->done);
 platform_set_drvdata(pdev,a);
 sysfs_bin_attr_init(&a->data_attr);
 a->data_attr.attr.name="wave_data";
 a->data_attr.attr.mode=0400;
 a->data_attr.size=samples*2;
 a->data_attr.read=data_read;
 ret=device_create_bin_file(&pdev->dev,&a->data_attr);
 if (ret) goto dma_release;
 ret=device_create_file(&pdev->dev,&dev_attr_capture);
 if (ret) { device_remove_bin_file(&pdev->dev,&a->data_attr); goto dma_release; }
 dev_info(&pdev->dev,"ADC finite waveform capture, ch%u diff=0x%x, %u samples, no cyclic DMA\n",a->channel,a->diff_mask,samples);
 return 0;
dma_release:
 dma_release_channel(a->dma);
 return ret;
}
static int wave_remove(struct platform_device *pdev)
{
 struct wave_adc *a=platform_get_drvdata(pdev);
 device_remove_file(&pdev->dev,&dev_attr_capture);
 device_remove_bin_file(&pdev->dev,&a->data_attr);
 dmaengine_terminate_sync(a->dma);
 dma_release_channel(a->dma);
 return 0;
}
static struct platform_driver wave_driver={
 .probe=wave_probe,.remove=wave_remove,.driver={.name="mp135_pf12_wave"},
};
module_platform_driver(wave_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("STM32MP135 PF12 finite DMA waveform capture, ADC1 INP6");
