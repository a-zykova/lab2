#include "OrderSystem.h"
#include <utility>

// КОНКРЕТНЫЕ ДОСТАВКИ 

Money CourierShipping::computeCost(Weight w, const std::string&) const {
    if (!supportsWeight(w)) {
        throw std::invalid_argument("Курьерская доставка недоступна для веса " + w.format());
    }
    return Money::fromRubles(500.0);
}

Money PickupShipping::computeCost(Weight w, const std::string&) const {
    if (!supportsWeight(w)) {
        throw std::invalid_argument("Самовывоз недоступен для веса " + w.format());
    }
    return Money::fromRubles(0.0);
}

Money PostalShipping::computeCost(Weight w, const std::string&) const {
    if (!supportsWeight(w)) {
        throw std::invalid_argument("Почтовая пересылка недоступна для веса " + w.format());
    }
    return Money::fromRubles(200.0);
}

ShippingProxy::ShippingProxy(std::shared_ptr<IShippingStrategy> target,
    std::set<std::string> regions,
    Weight maxWeight)
    : target_(std::move(target)),
    supportedRegions_(std::move(regions)),
    maxAllowedWeight_(maxWeight) {
    if (!target_) {
        throw std::invalid_argument("Целевая стратегия доставки не может быть nullptr");
    }
}

std::string ShippingProxy::makeCacheKey(Weight w, const std::string& region) const {
    return target_->name() + "|v" + std::to_string(target_->tariffVersion())
        + "|" + std::to_string(w.grams()) + "g|" + region;
}

void ShippingProxy::recordLog(const std::string& entry) const {
    auditLog_.push_back(entry);
}

bool ShippingProxy::supportsWeight(Weight totalWeight) const {
    return totalWeight <= maxAllowedWeight_ && target_->supportsWeight(totalWeight);
}

bool ShippingProxy::isAvailable(Weight totalWeight, const std::string& region) const {
    if (supportedRegions_.find(region) == supportedRegions_.end()) {
        return false;
    }
    if (totalWeight > maxAllowedWeight_) {
        return false;
    }
    return target_->supportsWeight(totalWeight);
}

Money ShippingProxy::computeCost(Weight totalWeight, const std::string& region) const {
    // 1. Сначала всегда проверяем доступность (включая кэш)
    if (supportedRegions_.find(region) == supportedRegions_.end()) {
        recordLog("[DENIED] " + target_->name() + ": регион '" + region + "' не обслуживается");
        throw std::runtime_error("Доставка в регион '" + region + "' недоступна");
    }
    if (totalWeight > maxAllowedWeight_) {
        recordLog("[DENIED] " + target_->name() + ": превышен общий лимит веса (" + totalWeight.format() + ")");
        throw std::runtime_error("Превышен максимальный допустимый вес сервиса");
    }
    if (!target_->supportsWeight(totalWeight)) {
        recordLog("[DENIED] " + target_->name() + ": вес " + totalWeight.format() + " превышает лимит тарифа");
        throw std::runtime_error("Вес заказа превышает лимит выбранного способа доставки");
    }

    // 2. Проверка кэша по всем значимым входам тарифа
    std::string key = makeCacheKey(totalWeight, region);
    auto it = quoteCache_.find(key);
    if (it != quoteCache_.end()) {
        recordLog("[CACHE HIT] " + target_->name() + " | " + region + " | " + totalWeight.format() + " -> " + it->second.format());
        return it->second;
    }

    // 3. Расчёт через реальную стратегию и сохранение в кэш
    Money cost = target_->computeCost(totalWeight, region);
    quoteCache_.emplace(key, cost);
    recordLog("[CALCULATED] " + target_->name() + " | " + region + " | " + totalWeight.format() + " -> " + cost.format());
    return cost;
}


ItemsPercentPromotion::ItemsPercentPromotion(int percent) : percent_(percent) {
    if (percent < 0 || percent > 100) {
        throw std::invalid_argument("Процент скидки должен быть от 0 до 100");
    }
}

void ItemsPercentPromotion::applyTo(Order& order) const {
    order.setItemsDiscountPercent(percent_);
}

BonusCashbackPromotion::BonusCashbackPromotion(int percent) : percent_(percent) {
    if (percent < 0 || percent > 100) {
        throw std::invalid_argument("Процент кэшбэка должен быть от 0 до 100");
    }
}

void BonusCashbackPromotion::applyTo(Order& order) const {
    order.setPendingCashbackPercent(percent_);
}

void FreeShippingPromotion::applyTo(Order& order) const {
    order.enableFreeShipping();
}

GiftItemPromotion::GiftItemPromotion(std::shared_ptr<Product> gift)
    : giftProduct_(std::move(gift)) {
    if (!giftProduct_) {
        throw std::invalid_argument("Подарочный товар не может быть nullptr");
    }
}

void GiftItemPromotion::applyTo(Order& order) const {
    if (!order.hasGift()) {
        order.addGiftLine(*giftProduct_);
        order.markGiftGranted();
    }
}


Order::Order(std::string customer, std::string region)
    : id_(nextOrderId_++), customer_(std::move(customer)), region_(std::move(region)) {
    if (customer_.empty()) {
        throw std::invalid_argument("Имя клиента не может быть пустым");
    }
    if (region_.empty()) {
        throw std::invalid_argument("Регион доставки не может быть пустым");
    }
}

void Order::ensureEditable() const {
    if (isLocked_ || status_ != OrderStatus::Created) {
        throw std::logic_error("Заказ #" + std::to_string(id_) + " уже зафиксирован и не подлежит изменению");
    }
}

bool Order::isValidTransition(OrderStatus next) const {
    switch (status_) {
    case OrderStatus::Created:
        return next == OrderStatus::Paid || next == OrderStatus::Cancelled;
    case OrderStatus::Paid:
        return next == OrderStatus::Shipped || next == OrderStatus::Cancelled;
    case OrderStatus::Shipped:
        return next == OrderStatus::Delivered;
    case OrderStatus::Delivered:
    case OrderStatus::Cancelled:
        return false;
    }
    return false;
}

Order& Order::addProduct(Product& product, int qty) {
    ensureEditable();
    if (qty <= 0) {
        throw std::invalid_argument("Количество товара в заказе должно быть больше 0");
    }
    if (product.stock().value() < qty) {
        throw std::runtime_error("Недостаточно товара '" + product.title() + "' на складе");
    }

    // Если товар уже есть в заказе (не подарочный), увеличиваем его количество
    for (auto& line : lines_) {
        if (!line.isGift && line.productId == product.id()) {
            if (product.stock().value() < line.orderedQty.value() + qty) {
                throw std::runtime_error("Суммарное количество превышает складской остаток");
            }
            line.orderedQty.adjust(qty);
            return *this;
        }
    }

    lines_.push_back(OrderLine{
        product.id(),
        product.title(),
        product.unitPrice(),
        product.unitWeight(),
        Quantity(qty),
        false
        });
    return *this;
}

Order& Order::addGiftLine(const Product& giftProduct) {
    ensureEditable();
    lines_.push_back(OrderLine{
        giftProduct.id(),
        giftProduct.title() + " [ПОДАРОК]",
        Money(0),
        giftProduct.unitWeight(),
        Quantity(1),
        true
        });
    return *this;
}

Order& Order::assignShipping(std::shared_ptr<ShippingProxy> shipping) {
    ensureEditable();
    if (!shipping) {
        throw std::invalid_argument("Способ доставки не может быть nullptr");
    }
    if (!shipping->isAvailable(totalWeight(), region_)) {
        // Вызываем computeCost, чтобы прокси записал причину отказа в свой аудит-лог
        shipping->computeCost(totalWeight(), region_);
    }
    shipping_ = std::move(shipping);
    return *this;
}

Order& Order::applyPromotion(std::shared_ptr<IPromotion> promo) {
    ensureEditable();
    if (!promo) {
        throw std::invalid_argument("Промоакция не может быть nullptr");
    }
    promo->applyTo(*this);
    promotions_.push_back(std::move(promo));
    return *this;
}

void Order::setItemsDiscountPercent(int pct) {
    ensureEditable();
    if (pct < 0 || pct > 100) {
        throw std::invalid_argument("Некорректный процент скидки");
    }
    itemsDiscountPercent_ = pct;
}

void Order::setPendingCashbackPercent(int pct) {
    ensureEditable();
    if (pct < 0 || pct > 100) {
        throw std::invalid_argument("Некорректный процент кэшбэка");
    }
    Money baseForCashback = discountedItemsSubtotal();
    pendingCashback_ = baseForCashback.applyPercent(pct);
}

Weight Order::totalWeight() const {
    Weight total(0);
    for (const auto& line : lines_) {
        total = total + line.lineWeight();
    }
    return total;
}

Money Order::rawItemsSubtotal() const {
    Money sum(0);
    for (const auto& line : lines_) {
        sum = sum + line.lineTotal();
    }
    return sum;
}

Money Order::discountedItemsSubtotal() const {
    Money raw = rawItemsSubtotal();
    Money discount = raw.applyPercent(itemsDiscountPercent_);
    return raw - discount;
}

Money Order::shippingCost() const {
    if (isLocked_) {
        return lockedShipping_;
    }
    if (!shipping_) {
        return Money(0);
    }
    Money baseCost = shipping_->computeCost(totalWeight(), region_);
    return freeShipping_ ? Money(0) : baseCost;
}

Money Order::totalPayable() const {
    if (isLocked_) {
        return lockedTotal_;
    }
    return discountedItemsSubtotal() + shippingCost();
}

void Order::changeStatus(OrderStatus nextStatus) {
    // Повторная установка того же статуса не создаёт событие
    if (status_ == nextStatus) {
        return;
    }
    if (!isValidTransition(nextStatus)) {
        throw std::logic_error("Недопустимый переход статуса заказа #" + std::to_string(id_)
            + ": " + statusToString(status_) + " -> " + statusToString(nextStatus));
    }

    OrderStatus prev = status_;

    // Фиксируем сумму и начисляем бонусы один раз при оплате
    if (nextStatus == OrderStatus::Paid && !isLocked_) {
        if (lines_.empty()) {
            throw std::logic_error("Нельзя оплатить пустой заказ");
        }
        Money ship = shippingCost();
        Money total = discountedItemsSubtotal() + ship;
        lockedShipping_ = ship;
        lockedTotal_ = total;
        isLocked_ = true;
        creditedBonus_ = pendingCashback_;
    }

    status_ = nextStatus;

    OrderStatusEvent ev{
        id_,
        customer_,
        prev,
        status_,
        isLocked_ ? lockedTotal_ : totalPayable()
    };
    notifyListeners(ev);
}

std::string Order::summary() const {
    std::ostringstream oss;
    oss << "=== Заказ #" << id_ << " ===\n"
        << "Клиент: " << customer_ << " | Регион: " << region_ << "\n"
        << "Статус: " << statusToString(status_) << "\n"
        << "Позиции (" << lines_.size() << "):\n";

    for (const auto& line : lines_) {
        oss << "  - " << line.title
            << " x" << line.orderedQty.value()
            << " (" << line.lineWeight().format() << ")"
            << " = " << line.lineTotal().format() << "\n";
    }

    oss << "Общий вес: " << totalWeight().format() << "\n"
        << "Товары (без скидки): " << rawItemsSubtotal().format() << "\n"
        << "Товары (со скидкой " << itemsDiscountPercent_ << "%): " << discountedItemsSubtotal().format() << "\n"
        << "Доставка: " << (shipping_ ? shipping_->name() : "Не выбрана")
        << " (" << shippingCost().format() << (freeShipping_ ? ", Бесплатно по акции" : "") << ")\n"
        << "ИТОГО К ОПЛАТЕ: " << totalPayable().format() << "\n"
        << "Бонусный кэшбэк: " << (isLocked_ ? creditedBonus_.format() : pendingCashback_.format() + " (ожидает оплаты)");
    return oss.str();
}


std::shared_ptr<Order> OrderCenter::createOrder(const std::string& customer, const std::string& region) {
    if (customer.empty() || region.empty()) {
        throw std::invalid_argument("Для создания заказа требуются непустые имя клиента и регион");
    }
    if (activeOrdersCount(customer) >= kMaxActiveOrdersPerCustomer) {
        throw std::runtime_error("Превышен лимит активных заказов ("
            + std::to_string(kMaxActiveOrdersPerCustomer) + ") для клиента: " + customer);
    }

    auto order = std::make_shared<Order>(customer, region);
    order->subscribe(this);
    orders_.push_back(order);
    return order;
}

int OrderCenter::activeOrdersCount(const std::string& customer) const {
    int count = 0;
    for (const auto& order : orders_) {
        if (order->customer() == customer &&
            order->status() != OrderStatus::Delivered &&
            order->status() != OrderStatus::Cancelled) {
            ++count;
        }
    }
    return count;
}

Money OrderCenter::customerBonuses(const std::string& customer) const {
    auto it = customerBonusWallet_.find(customer);
    return (it != customerBonusWallet_.end()) ? it->second : Money(0);
}

void OrderCenter::onOrderStatusChanged(const OrderStatusEvent& event) {
    if (event.currentStatus == OrderStatus::Paid && event.previousStatus == OrderStatus::Created) {
        grossTurnover_ = grossTurnover_ + event.orderAmount;

        for (const auto& o : orders_) {
            if (o->id() == event.orderId && o->creditedBonus() > Money(0)) {
                customerBonusWallet_[event.customer] = customerBonusWallet_[event.customer] + o->creditedBonus();
                break;
            }
        }
    }
    else if (event.currentStatus == OrderStatus::Cancelled) {
        // Если заказ был оплачен до отмены, оформляем возврат в статистике
        if (event.previousStatus == OrderStatus::Paid) {
            totalRefunds_ = totalRefunds_ + event.orderAmount;
        }
    }
}
